//! C interface for the time-zone table and daylight-saving rules (see
//! `include/shackbox_tz.h`).
//!
//! The table file (`TZ.BIN`) sits on the SD card; the firmware gives size
//! and read callbacks. `sbx_tz_open` checks it once (it reads the whole
//! file for the CRC); each lookup then reads a few hundred bytes.
//! Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_int, c_void};
use tz::file::{Error, Source, Table};
use tz::rules::offset_at;
use tz::{Rule, Zone};

/// Where the bytes come from (C: `struct sbx_tzsrc`).
#[repr(C)]
pub struct CSource {
    pub size: Option<extern "C" fn(ctx: *mut c_void) -> u32>,
    /// Read up to `n` bytes at `offset`; returns how many were read.
    pub read: Option<extern "C" fn(ctx: *mut c_void, offset: u32, buf: *mut u8, n: u32) -> u32>,
    pub ctx: *mut c_void,
}

struct Wrap<'a>(&'a CSource);

impl Source for Wrap<'_> {
    fn len(&self) -> u32 {
        self.0.size.map_or(0, |f| f(self.0.ctx))
    }
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize {
        let Some(f) = self.0.read else { return 0 };
        let n = f(self.0.ctx, offset, buf.as_mut_ptr(), buf.len() as u32) as usize;
        n.min(buf.len())
    }
}

/// A zone (C: `struct sbx_tz_zone`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxTzZone {
    /// Standard offset, minutes east of UTC.
    pub std_min: i32,
    /// 0 none, 1 US/Canada, 2 EU, 3 south-east Australia, 4 New Zealand,
    /// 255 a rule not built in.
    pub rule: i32,
}

/// The offset in force (C: `struct sbx_tz_offset`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxTzOffset {
    pub minutes: i32,
    pub dst: i32,
    /// 0 when the place keeps a daylight-saving rule not built in.
    pub known: i32,
}

struct Global(UnsafeCell<Option<Table>>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(None));

fn st() -> &'static mut Option<Table> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

fn code(e: Error) -> c_int {
    match e {
        Error::Format => -1,
        Error::Crc => -2,
        Error::Read => -3,
        Error::Row => -4,
    }
}

/// Check the table and keep its header for lookups: 0, or -1 not a table,
/// -2 damaged (CRC), -3 a read failed.
///
/// # Safety
/// `src` points to a `struct sbx_tzsrc` whose callbacks work.
#[no_mangle]
pub unsafe extern "C" fn sbx_tz_open(src: *const CSource) -> c_int {
    let Some(s) = (unsafe { src.as_ref() }) else {
        return -3;
    };
    *st() = None;
    match Table::open(&mut Wrap(s)) {
        Ok(t) => {
            *st() = Some(t);
            0
        }
        Err(e) => code(e),
    }
}

/// The zone at a position (microdegrees, north and east positive): 0, or
/// -3 a read failed, -4 the table is damaged there, -5 not opened.
///
/// # Safety
/// `src` as for `sbx_tz_open` (the same file); `out` points to one
/// `struct sbx_tz_zone`.
#[no_mangle]
pub unsafe extern "C" fn sbx_tz_lookup(
    src: *const CSource,
    lat_udeg: i32,
    lon_udeg: i32,
    out: *mut SbxTzZone,
) -> c_int {
    let (Some(s), false) = (unsafe { src.as_ref() }, out.is_null()) else {
        return -3;
    };
    let Some(t) = st().as_ref() else { return -5 };
    match t.lookup(&mut Wrap(s), lat_udeg, lon_udeg) {
        Ok(z) => {
            unsafe {
                *out = SbxTzZone {
                    std_min: z.std_min as i32,
                    rule: z.rule.code() as i32,
                }
            };
            0
        }
        Err(e) => code(e),
    }
}

/// The offset in force in a zone at `unix` (seconds since 1970, UTC): 0,
/// or -1 for a bad zone.
///
/// # Safety
/// `zone` and `out` point to one struct each.
#[no_mangle]
pub unsafe extern "C" fn sbx_tz_offset(
    zone: *const SbxTzZone,
    unix: i64,
    out: *mut SbxTzOffset,
) -> c_int {
    let (Some(z), false) = (unsafe { zone.as_ref() }, out.is_null()) else {
        return -1;
    };
    let (Ok(std_min), Some(rule)) = (
        i16::try_from(z.std_min),
        u8::try_from(z.rule).ok().and_then(Rule::from_code),
    ) else {
        return -1;
    };
    if !(-12 * 60..=14 * 60).contains(&std_min) {
        return -1;
    }
    let o = offset_at(Zone { std_min, rule }, unix);
    unsafe {
        *out = SbxTzOffset {
            minutes: o.minutes as i32,
            dst: o.dst as i32,
            known: o.known as i32,
        }
    };
    0
}
