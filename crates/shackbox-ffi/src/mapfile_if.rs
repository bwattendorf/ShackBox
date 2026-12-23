//! C interface for the baked street-map files (see `include/shackbox_mapfile.h`).
//!
//! The file sits on the SD card; the firmware gives size and read callbacks. The
//! map window is the one set with `sbx_map_set_view`, so the street map,
//! the stations and the radar-less map screen share it. About 1.3 kB of
//! static memory (one read-ahead chunk and one record). Integers and
//! pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_int, c_void};
use mapfile::{Drawer, Error, Info, Item, Source};

/// Where the bytes come from (same layout as `struct sbx_mapsrc`).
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
        let Some(f) = self.0.read else {
            return 0;
        };
        let n = f(self.0.ctx, offset, buf.as_mut_ptr(), buf.len() as u32) as usize;
        n.min(buf.len())
    }
}

/// What a file's header says (same layout as `struct sbx_mapinfo`).
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct CInfo {
    pub min_lat_e6: i32,
    pub min_lon_e6: i32,
    pub max_lat_e6: i32,
    pub max_lon_e6: i32,
    pub step_e6: u32,
    pub records: u32,
    pub payload_len: u32,
}

fn code(e: Error) -> c_int {
    match e {
        Error::Short => -1,
        Error::Magic => -2,
        Error::Version => -3,
        Error::Header => -4,
        Error::Crc => -5,
        Error::Record => -6,
    }
}

/// Check a file (header, sizes, checksum over all of it) and fill `info`.
/// 0, or negative: -1 short or cut, -2 not a map file, -3 unknown version,
/// -4 bad header, -5 checksum, -6 bad record, -7 bad arguments.
///
/// # Safety
/// `src` and `info` are valid; the callbacks work.
#[no_mangle]
pub unsafe extern "C" fn sbx_mapfile_open(src: *const CSource, info: *mut CInfo) -> c_int {
    let (Some(src), Some(info)) = (unsafe { src.as_ref() }, unsafe { info.as_mut() }) else {
        return -7;
    };
    match mapfile::open(&mut Wrap(src)) {
        Ok(i) => {
            *info = CInfo {
                min_lat_e6: i.min_lat_e6,
                min_lon_e6: i.min_lon_e6,
                max_lat_e6: i.max_lat_e6,
                max_lon_e6: i.max_lon_e6,
                step_e6: i.step_e6,
                records: i.records,
                payload_len: i.payload_len,
            };
            0
        }
        Err(e) => code(e),
    }
}

fn to_info(c: &CInfo) -> Info {
    Info {
        min_lat_e6: c.min_lat_e6,
        min_lon_e6: c.min_lon_e6,
        max_lat_e6: c.max_lat_e6,
        max_lon_e6: c.max_lon_e6,
        step_e6: c.step_e6,
        records: c.records,
        payload_len: c.payload_len,
    }
}

/// Of `n` opened files, the one to use at a position: the smallest that
/// covers it. Its index, or -1 if none does. Entries that failed to open
/// should have `records == 0` and are skipped.
///
/// # Safety
/// `infos` holds `n` entries.
#[no_mangle]
pub unsafe extern "C" fn sbx_mapfile_pick(
    infos: *const CInfo,
    n: u32,
    lat_e6: i32,
    lon_e6: i32,
) -> c_int {
    if infos.is_null() {
        return -1;
    }
    let src = unsafe { core::slice::from_raw_parts(infos, n as usize) };
    let mut best: Option<(u64, usize)> = None;
    for (i, c) in src.iter().enumerate() {
        if c.records == 0 {
            continue;
        }
        let f = to_info(c);
        if f.covers(lat_e6, lon_e6) && best.is_none_or(|(a, _)| f.area() < a) {
            best = Some((f.area(), i));
        }
    }
    best.map_or(-1, |(_, i)| i as c_int)
}

pub type SegmentFn = extern "C" fn(ctx: *mut c_void, kind: u8, x0: i16, y0: i16, x1: i16, y1: i16);
pub type LabelFn =
    extern "C" fn(ctx: *mut c_void, kind: u8, x: i16, y: i16, text: *const u8, len: u8);

struct Global(UnsafeCell<Drawer>);
// One task only.
unsafe impl Sync for Global {}
// All zeros, so it stays in .bss.
static D: Global = Global(UnsafeCell::new(Drawer::new()));

/// Draw an opened file through the window set with `sbx_map_set_view`:
/// every visible line piece (clipped, in pixels) goes to `segment`, every
/// label inside the window to `label`. Kinds: 0 minor road, 1 major road,
/// 2 highway, 3 water. 0, or negative as for open (-8: no map view set).
/// A file outside the window is not read.
///
/// # Safety
/// `src` and `info` are valid, `info` as `sbx_mapfile_open` filled it; the
/// callbacks work and must not call back into this interface.
#[no_mangle]
pub unsafe extern "C" fn sbx_mapfile_draw(
    src: *const CSource,
    info: *const CInfo,
    ctx: *mut c_void,
    segment: Option<SegmentFn>,
    label: Option<LabelFn>,
) -> c_int {
    let (Some(src), Some(info)) = (unsafe { src.as_ref() }, unsafe { info.as_ref() }) else {
        return -7;
    };
    let Some(view) = crate::map_if::view().as_ref() else {
        return -8;
    };
    // SAFETY: single task, no re-entry.
    let d = unsafe { &mut *D.0.get() };
    let r = d.draw(&mut Wrap(src), &to_info(info), view, |it| match it {
        Item::Segment {
            kind,
            x0,
            y0,
            x1,
            y1,
        } => {
            if let Some(f) = segment {
                f(ctx, kind.code(), x0, y0, x1, y1);
            }
        }
        Item::Label { kind, x, y, text } => {
            if let Some(f) = label {
                f(ctx, kind, x, y, text.as_ptr(), text.len() as u8);
            }
        }
    });
    match r {
        Ok(()) => 0,
        Err(e) => code(e),
    }
}

// ---- Both versions, with working memory the caller lends --------------------

use mapfile::tiles::{Map, Stats, TileReader, MAX_CREDIT, MAX_LEVELS, MIN_WORK};

/// A file of either version (same layout as `struct sbx_mapinfo2`).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct CInfo2 {
    pub min_lat_e6: i32,
    pub min_lon_e6: i32,
    pub max_lat_e6: i32,
    pub max_lon_e6: i32,
    pub step_e6: u32,
    pub version: u8,
    pub nlevels: u8,
    pub credit_len: u8,
    pub reserved: u8,
    pub level_min_m_per_px: [u32; MAX_LEVELS],
    pub level_shift: [u8; MAX_LEVELS],
    pub level_kinds: [u8; MAX_LEVELS],
    pub level_labels: [u8; MAX_LEVELS],
    pub index_len: u32,
    pub data_len: u32,
    pub records: u32,
    pub payload_len: u32,
    pub credit: [u8; MAX_CREDIT],
}

impl Default for CInfo2 {
    fn default() -> Self {
        CInfo2 {
            min_lat_e6: 0,
            min_lon_e6: 0,
            max_lat_e6: 0,
            max_lon_e6: 0,
            step_e6: 0,
            version: 0,
            nlevels: 0,
            credit_len: 0,
            reserved: 0,
            level_min_m_per_px: [0; MAX_LEVELS],
            level_shift: [0; MAX_LEVELS],
            level_kinds: [0; MAX_LEVELS],
            level_labels: [0; MAX_LEVELS],
            index_len: 0,
            data_len: 0,
            records: 0,
            payload_len: 0,
            credit: [0; MAX_CREDIT],
        }
    }
}

fn from_map(m: &Map) -> CInfo2 {
    let mut c = CInfo2 {
        min_lat_e6: m.info.min_lat_e6,
        min_lon_e6: m.info.min_lon_e6,
        max_lat_e6: m.info.max_lat_e6,
        max_lon_e6: m.info.max_lon_e6,
        step_e6: m.info.step_e6,
        version: m.version,
        nlevels: m.nlevels,
        credit_len: m.credit_len,
        index_len: m.index_len,
        data_len: m.data_len,
        records: m.info.records,
        payload_len: m.info.payload_len,
        credit: m.credit,
        ..CInfo2::default()
    };
    for (i, l) in m.levels.iter().enumerate() {
        c.level_min_m_per_px[i] = l.min_m_per_px;
        c.level_shift[i] = l.shift;
        c.level_kinds[i] = l.kinds;
        c.level_labels[i] = l.labels;
    }
    c
}

fn to_map(c: &CInfo2) -> Map {
    let mut levels = [mapfile::Level::default(); MAX_LEVELS];
    for (i, l) in levels.iter_mut().enumerate() {
        *l = mapfile::Level {
            min_m_per_px: c.level_min_m_per_px[i],
            shift: c.level_shift[i],
            kinds: c.level_kinds[i],
            labels: c.level_labels[i],
        };
    }
    Map {
        version: c.version,
        info: Info {
            min_lat_e6: c.min_lat_e6,
            min_lon_e6: c.min_lon_e6,
            max_lat_e6: c.max_lat_e6,
            max_lon_e6: c.max_lon_e6,
            step_e6: c.step_e6,
            records: c.records,
            payload_len: c.payload_len,
        },
        levels,
        nlevels: c.nlevels.min(MAX_LEVELS as u8),
        credit: c.credit,
        credit_len: c.credit_len.min(MAX_CREDIT as u8),
        index_len: c.index_len,
        data_len: c.data_len,
    }
}

/// What one draw did (same layout as `struct sbx_mapstats`).
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct CStats {
    pub level: u32,
    pub tiles: u32,
    pub bytes: u32,
    pub reads: u32,
}

impl From<Stats> for CStats {
    fn from(s: Stats) -> Self {
        CStats {
            level: u32::from(s.level),
            tiles: s.tiles,
            bytes: s.bytes,
            reads: s.reads,
        }
    }
}

/// Least working memory for the `_in` calls, in bytes.
#[no_mangle]
pub extern "C" fn sbx_mapfile_work_min() -> u32 {
    MIN_WORK as u32
}

/// Open a file of either version: version 1 as `sbx_mapfile_open` (CRC over
/// all of it); version 2 its header and index (each with a CRC). 0 or a
/// negative code as for `sbx_mapfile_open`.
///
/// # Safety
/// `src` and `info` are valid; the callbacks work.
#[no_mangle]
pub unsafe extern "C" fn sbx_mapfile_open2(src: *const CSource, info: *mut CInfo2) -> c_int {
    let (Some(src), Some(info)) = (unsafe { src.as_ref() }, unsafe { info.as_mut() }) else {
        return -7;
    };
    match mapfile::open_map(&mut Wrap(src)) {
        Ok(m) => {
            *info = from_map(&m);
            0
        }
        Err(e) => code(e),
    }
}

/// Of `n` files opened with `sbx_mapfile_open2`, the smallest that covers
/// the position; -1 if none. Entries with `version == 0` are skipped.
///
/// # Safety
/// `infos` holds `n` entries.
#[no_mangle]
pub unsafe extern "C" fn sbx_mapfile_pick2(
    infos: *const CInfo2,
    n: u32,
    lat_e6: i32,
    lon_e6: i32,
) -> c_int {
    if infos.is_null() {
        return -1;
    }
    let src = unsafe { core::slice::from_raw_parts(infos, n as usize) };
    let mut best: Option<(u64, usize)> = None;
    for (i, c) in src.iter().enumerate() {
        if c.version == 0 {
            continue;
        }
        let f = to_map(c).info;
        if f.covers(lat_e6, lon_e6) && best.is_none_or(|(a, _)| f.area() < a) {
            best = Some((f.area(), i));
        }
    }
    best.map_or(-1, |(_, i)| i as c_int)
}

/// The zoom level a window of `m_per_px` uses (0 for version 1).
///
/// # Safety
/// `info` is valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_mapfile_level(info: *const CInfo2, m_per_px: u32) -> c_int {
    let Some(info) = (unsafe { info.as_ref() }) else {
        return -7;
    };
    to_map(info).level_for(m_per_px) as c_int
}

/// The working memory: `work_len` bytes at `work`, at least
/// `sbx_mapfile_work_min()`.
unsafe fn lent<'a>(work: *mut c_void, work_len: u32) -> Option<TileReader<'a>> {
    if work.is_null() {
        return None;
    }
    // SAFETY: the caller lends `work_len` bytes for the call.
    let buf = unsafe { core::slice::from_raw_parts_mut(work as *mut u8, work_len as usize) };
    TileReader::new(buf)
}

/// Draw a file of either version through the window of `sbx_map_set_view`,
/// with `work_len` bytes of working memory at `work` (at least
/// `sbx_mapfile_work_min()`; more is a bigger read-ahead, and a tile that
/// fits is read from the card once). Version 2 reads only the tiles of the
/// window at the level for its scale, each checked against its CRC. Kinds as
/// `sbx_mapfile_draw` plus 4 coastline; label kinds 0 place, 2 city, 3 town,
/// 4 village, 5 hamlet. `stats` may be NULL. 0, or negative as for open
/// (-8 no window set, -9 work memory missing or too small).
///
/// # Safety
/// `work` holds `work_len` bytes not used elsewhere during the call; `src`
/// and `info` are valid (`info` as `sbx_mapfile_open2` filled it); the
/// callbacks work and do not call back into this interface.
#[no_mangle]
pub unsafe extern "C" fn sbx_mapfile_draw_in(
    work: *mut c_void,
    work_len: u32,
    src: *const CSource,
    info: *const CInfo2,
    ctx: *mut c_void,
    segment: Option<SegmentFn>,
    label: Option<LabelFn>,
    stats: *mut CStats,
) -> c_int {
    let (Some(src), Some(info)) = (unsafe { src.as_ref() }, unsafe { info.as_ref() }) else {
        return -7;
    };
    let Some(view) = crate::map_if::view().as_ref().copied() else {
        return -8;
    };
    let Some(mut r) = (unsafe { lent(work, work_len) }) else {
        return -9;
    };
    let res = r.draw(&mut Wrap(src), &to_map(info), &view, |it| match it {
        Item::Segment {
            kind,
            x0,
            y0,
            x1,
            y1,
        } => {
            if let Some(f) = segment {
                f(ctx, kind.code(), x0, y0, x1, y1);
            }
        }
        Item::Label { kind, x, y, text } => {
            if let Some(f) = label {
                f(ctx, kind, x, y, text.as_ptr(), text.len() as u8);
            }
        }
    });
    match res {
        Ok(s) => {
            if let Some(out) = unsafe { stats.as_mut() } {
                *out = s.into();
            }
            0
        }
        Err(e) => code(e),
    }
}

/// Check every tile of a version 2 file (CRC and records), e.g. once when a
/// new file appears on the card; reads the whole file. Version 1 files were
/// checked whole when opened. 0, or negative as for open (-9 as above).
///
/// # Safety
/// As `sbx_mapfile_draw_in`.
#[no_mangle]
pub unsafe extern "C" fn sbx_mapfile_verify_in(
    work: *mut c_void,
    work_len: u32,
    src: *const CSource,
    info: *const CInfo2,
) -> c_int {
    let (Some(src), Some(info)) = (unsafe { src.as_ref() }, unsafe { info.as_ref() }) else {
        return -7;
    };
    let Some(mut r) = (unsafe { lent(work, work_len) }) else {
        return -9;
    };
    match r.verify(&mut Wrap(src), &to_map(info)) {
        Ok(_) => 0,
        Err(e) => code(e),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    // The hand-made file from tools/mapbake/tests/roundtrip.rs.
    const F: [u8; 66] = [
        0x4f, 0x37, 0x4d, 0x50, 0x01, 0x00, 0x00, 0x00, 0x80, 0xde, 0x80, 0x02, 0x40, 0xa0, 0xc4,
        0xfb, 0x20, 0x65, 0x82, 0x02, 0xe0, 0x26, 0xc6, 0xfb, 0x0a, 0x00, 0x00, 0x00, 0x02, 0x00,
        0x00, 0x00, 0x1a, 0x00, 0x00, 0x00, 0x01, 0x0a, 0x00, 0x01, 0x03, 0x00, 0x64, 0xc8, 0x01,
        0x64, 0x00, 0x00, 0x78, 0x02, 0x0a, 0x00, 0x00, 0x2c, 0x01, 0x90, 0x01, 0x04, 0x50, 0x69,
        0x6e, 0x65, 0xf0, 0x6c, 0x91, 0x8d,
    ];

    extern "C" fn size(ctx: *mut c_void) -> u32 {
        unsafe { (*(ctx as *const Vec<u8>)).len() as u32 }
    }
    extern "C" fn read(ctx: *mut c_void, off: u32, buf: *mut u8, n: u32) -> u32 {
        let v = unsafe { &*(ctx as *const Vec<u8>) };
        let Some(rest) = v.get(off as usize..) else {
            return 0;
        };
        let k = rest.len().min(n as usize);
        unsafe { core::ptr::copy_nonoverlapping(rest.as_ptr(), buf, k) };
        k as u32
    }
    #[derive(Default)]
    struct Seen {
        segs: Vec<(u8, i16, i16, i16, i16)>,
        labels: Vec<Vec<u8>>,
    }
    extern "C" fn on_seg(ctx: *mut c_void, k: u8, a: i16, b: i16, c: i16, d: i16) {
        unsafe { (*(ctx as *mut Seen)).segs.push((k, a, b, c, d)) };
    }
    extern "C" fn on_label(ctx: *mut c_void, _k: u8, _x: i16, _y: i16, t: *const u8, n: u8) {
        unsafe {
            (*(ctx as *mut Seen))
                .labels
                .push(core::slice::from_raw_parts(t, n as usize).to_vec())
        };
    }

    #[test]
    fn open_pick_and_draw_through_the_c_callbacks() {
        let _g = crate::SHARED.lock().unwrap_or_else(|e| e.into_inner());
        let mut data = F.to_vec();
        let src = CSource {
            size: Some(size),
            read: Some(read),
            ctx: &mut data as *mut Vec<u8> as *mut c_void,
        };
        let mut info = CInfo::default();
        assert_eq!(
            unsafe { sbx_mapfile_open(core::ptr::null(), &mut info) },
            -7
        );
        assert_eq!(unsafe { sbx_mapfile_open(&src, &mut info) }, 0);
        assert_eq!((info.records, info.step_e6), (2, 10));
        // No view yet: refused.
        *crate::map_if::view() = None;
        assert_eq!(
            unsafe { sbx_mapfile_draw(&src, &info, core::ptr::null_mut(), None, None) },
            -8
        );
        assert_eq!(
            crate::map_if::sbx_map_set_view(42_001_000, -70_998_500, 2, 400, 400),
            0
        );
        let mut seen = Seen::default();
        let r = unsafe {
            sbx_mapfile_draw(
                &src,
                &info,
                &mut seen as *mut Seen as *mut c_void,
                Some(on_seg),
                Some(on_label),
            )
        };
        assert_eq!(r, 0);
        assert_eq!(seen.segs.len(), 2);
        assert!(seen.segs.iter().all(|s| s.0 == 1));
        assert_eq!(seen.labels, vec![b"Pine".to_vec()]);
        // Callbacks may be absent.
        assert_eq!(
            unsafe { sbx_mapfile_draw(&src, &info, core::ptr::null_mut(), None, None) },
            0
        );
        // A damaged copy is refused with a code, not a panic.
        data[40] ^= 1;
        assert_eq!(unsafe { sbx_mapfile_open(&src, &mut info) }, -5);
        // Picking: the file covers a point inside, not one outside; an unopened entry is skipped.
        let good = CInfo {
            min_lat_e6: 42_000_000,
            min_lon_e6: -71_000_000,
            max_lat_e6: 42_100_000,
            max_lon_e6: -70_900_000,
            step_e6: 10,
            records: 2,
            payload_len: 26,
        };
        let unopened = CInfo { records: 0, ..good };
        let list = [unopened, good];
        assert_eq!(
            unsafe { sbx_mapfile_pick(list.as_ptr(), 2, 42_050_000, -70_950_000) },
            1
        );
        assert_eq!(
            unsafe { sbx_mapfile_pick(list.as_ptr(), 2, 10_000_000, 10_000_000) },
            -1
        );
        *crate::map_if::view() = None;
    }
    // tools/mapbake/tests/ocean-tiles.o7m: a made-up tiled map in open water.
    const TILED: &[u8] = include_bytes!("../../../tools/mapbake/tests/ocean-tiles.o7m");

    #[test]
    fn tiled_files_open_pick_and_draw_with_lent_memory() {
        let _g = crate::SHARED.lock().unwrap_or_else(|e| e.into_inner());
        let mut data = TILED.to_vec();
        let src = CSource {
            size: Some(size),
            read: Some(read),
            ctx: &mut data as *mut Vec<u8> as *mut c_void,
        };
        let mut info = CInfo2::default();
        assert_eq!(unsafe { sbx_mapfile_open2(&src, &mut info) }, 0);
        assert_eq!((info.version, info.nlevels, info.step_e6), (2, 4, 10));
        assert_eq!(
            &info.credit[..usize::from(info.credit_len)],
            b"(c) OpenStreetMap contributors"
        );
        // The old entry point refuses version 2 plainly.
        let mut old = CInfo::default();
        assert_eq!(unsafe { sbx_mapfile_open(&src, &mut old) }, -3);
        assert_eq!(unsafe { sbx_mapfile_level(&info, 1) }, 0);
        assert_eq!(unsafe { sbx_mapfile_level(&info, 200) }, 2);
        let mut work = vec![0u8; sbx_mapfile_work_min() as usize];
        assert_eq!(
            unsafe {
                sbx_mapfile_verify_in(
                    work.as_mut_ptr() as *mut c_void,
                    work.len() as u32,
                    &src,
                    &info,
                )
            },
            0
        );
        *crate::map_if::view() = None;
        let mut st = CStats::default();
        let w = work.as_mut_ptr() as *mut c_void;
        let wl = work.len() as u32;
        assert_eq!(
            unsafe {
                sbx_mapfile_draw_in(
                    w,
                    wl,
                    &src,
                    &info,
                    core::ptr::null_mut(),
                    None,
                    None,
                    &mut st,
                )
            },
            -8
        );
        assert_eq!(
            crate::map_if::sbx_map_set_view(30_030_000, -40_030_000, 12, 480, 272),
            0
        );
        // Too little or no working memory.
        assert_eq!(
            unsafe {
                sbx_mapfile_draw_in(
                    w,
                    wl - 1,
                    &src,
                    &info,
                    core::ptr::null_mut(),
                    None,
                    None,
                    &mut st,
                )
            },
            -9
        );
        assert_eq!(
            unsafe {
                sbx_mapfile_draw_in(
                    core::ptr::null_mut(),
                    wl,
                    &src,
                    &info,
                    core::ptr::null_mut(),
                    None,
                    None,
                    &mut st,
                )
            },
            -9
        );
        let mut seen = Seen::default();
        assert_eq!(
            unsafe {
                sbx_mapfile_draw_in(
                    w,
                    wl,
                    &src,
                    &info,
                    &mut seen as *mut Seen as *mut c_void,
                    Some(on_seg),
                    Some(on_label),
                    &mut st,
                )
            },
            0
        );
        assert_eq!(st.level, 0);
        assert!(st.tiles >= 6 && seen.segs.len() > 100);
        assert!(seen.segs.iter().any(|s| s.0 == 4), "the coast is drawn");
        assert!(seen.labels.contains(&b"Port Nowhere".to_vec()));
        // Coarser: fewer pieces, level 2.
        assert_eq!(
            crate::map_if::sbx_map_set_view(30_030_000, -40_030_000, 200, 480, 272),
            0
        );
        let mut coarse = Seen::default();
        assert_eq!(
            unsafe {
                sbx_mapfile_draw_in(
                    w,
                    wl,
                    &src,
                    &info,
                    &mut coarse as *mut Seen as *mut c_void,
                    Some(on_seg),
                    Some(on_label),
                    core::ptr::null_mut(),
                )
            },
            0
        );
        assert!(!coarse.segs.is_empty() && coarse.segs.len() < seen.segs.len());
        // Version 1 files go through the same calls.
        let mut v1 = F.to_vec();
        let src1 = CSource {
            size: Some(size),
            read: Some(read),
            ctx: &mut v1 as *mut Vec<u8> as *mut c_void,
        };
        let mut info1 = CInfo2::default();
        assert_eq!(unsafe { sbx_mapfile_open2(&src1, &mut info1) }, 0);
        assert_eq!(info1.version, 1);
        assert_eq!(
            crate::map_if::sbx_map_set_view(42_001_000, -70_998_500, 2, 400, 400),
            0
        );
        let mut s1 = Seen::default();
        assert_eq!(
            unsafe {
                sbx_mapfile_draw_in(
                    w,
                    wl,
                    &src1,
                    &info1,
                    &mut s1 as *mut Seen as *mut c_void,
                    Some(on_seg),
                    Some(on_label),
                    core::ptr::null_mut(),
                )
            },
            0
        );
        assert_eq!(
            (s1.segs.len(), s1.labels.clone()),
            (2, vec![b"Pine".to_vec()])
        );
        // Picking: the tiled file covers the ocean point, the version 1 file its own.
        let list = [CInfo2::default(), info, info1];
        assert_eq!(
            unsafe { sbx_mapfile_pick2(list.as_ptr(), 3, 30_010_000, -40_010_000) },
            1
        );
        assert_eq!(
            unsafe { sbx_mapfile_pick2(list.as_ptr(), 3, 42_001_000, -70_998_000) },
            2
        );
        assert_eq!(unsafe { sbx_mapfile_pick2(list.as_ptr(), 3, 0, 0) }, -1);
        // A damaged tile is a checksum error when drawn, not a crash.
        let last = data.len() - 10;
        data[last] ^= 1;
        assert_eq!(
            crate::map_if::sbx_map_set_view(30_030_000, -40_030_000, 12, 480, 272),
            0
        );
        assert_eq!(unsafe { sbx_mapfile_verify_in(w, wl, &src, &info) }, -5);
        *crate::map_if::view() = None;
    }
}
