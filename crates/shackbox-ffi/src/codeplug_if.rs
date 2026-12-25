//! C interface for the code plug card file (see
//! `include/shackbox_codeplug.h`, docs/CODEPLUG.md and the `codeplug`
//! crate): open CODEPLUG.BIN through the firmware's own block reader, check
//! it, and look up channels, zones, sites, destinations and stations a
//! block at a time. The state is about 0.7 kB in the caller's work area
//! (`sbx_cp_size`); nothing is allocated. Integers and pointers only (no
//! float across the boundary); one task.
//!
//! Nothing here keys the radio or changes a transmit setting: a channel's
//! TX frequency is only what the file says, and tx_guard decides at key-up.

use crate::work;
use codeplug::compile;
use codeplug::reader::{ChanRec, DestRec, Near, PersonRec, Reader, SiteRec, Source, ZoneRec};
use core::ffi::{c_char, c_int, c_void};

const TAG: u32 = 0x5342_4350; // "SBCP"

/// The firmware's block reader: read block `block` (512 bytes at
/// block * 512 of CODEPLUG.BIN) into `buf`; 1 on success.
pub type SbxCpRead =
    Option<unsafe extern "C" fn(ctx: *mut c_void, block: u32, buf: *mut u8) -> c_int>;

struct CSource {
    read: SbxCpRead,
    ctx: *mut c_void,
}

impl Source for CSource {
    fn read(&mut self, n: u32, buf: &mut [u8; compile::BLOCK]) -> bool {
        match self.read {
            // SAFETY: the caller of sbx_cp_open promised `read` takes this
            // ctx and writes at most 512 bytes to buf.
            Some(f) => unsafe { f(self.ctx, n, buf.as_mut_ptr()) == 1 },
            None => false,
        }
    }
}

struct St {
    r: Reader<CSource>,
}

/// C: `struct sbx_cp_channel`.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct SbxCpChannel {
    pub rx_hz: u32,
    /// 0 for TX OFF.
    pub tx_hz: u32,
    pub dest_id: u32,
    pub lat_e6: i32,
    pub lon_e6: i32,
    pub ch: u16,
    pub nac: u16,
    pub tx_sq_value: u16,
    pub rx_sq_value: u16,
    pub dest_index: u16,
    pub mode: u8,
    pub flags: u8,
    pub code_a: u8,
    pub code_b: u8,
    pub dest_kind: u8,
    pub rxgroup: u8,
    pub module: u8,
    pub tx_sq_kind: u8,
    pub tx_sq_inv: u8,
    pub rx_sq_kind: u8,
    pub rx_sq_inv: u8,
    pub tx_rule: u8,
    pub name: [u8; 17],
    pub dest_text: [u8; 17],
    pub rpt1: [u8; 9],
    pub rpt2: [u8; 9],
    pub comment: [u8; 25],
    pub site: [u8; 11],
}

/// C: `struct sbx_cp_person`.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct SbxCpPerson {
    pub dmr1: u32,
    pub dmr2: u32,
    pub nxdn: u32,
    pub p25: u32,
    pub n_dmr: u8,
    pub call: [u8; 11],
    pub name: [u8; 25],
    pub city: [u8; 17],
    pub state: [u8; 13],
    pub country: [u8; 17],
}

/// C: `struct sbx_cp_dest`.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct SbxCpDest {
    pub id: u32,
    pub port: u16,
    pub mode: u8,
    pub kind: u8,
    pub module: u8,
    pub name: [u8; 17],
    pub network: [u8; 9],
    pub host: [u8; 31],
}

/// C: `struct sbx_cp_zone`.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct SbxCpZone {
    pub first: u32,
    pub n: u16,
    pub name: [u8; 17],
}

/// C: `struct sbx_cp_site`.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct SbxCpSite {
    pub first: u32,
    pub lat_e6: i32,
    pub lon_e6: i32,
    pub n: u16,
    pub has_pos: u8,
    pub call: [u8; 11],
}

/// C: `struct sbx_cp_near`.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct SbxCpNear {
    pub km: u32,
    pub ch: u16,
}

fn cstr<const N: usize>(src: &[u8]) -> [u8; N] {
    let t = codeplug::reader::text(src);
    let mut o = [0u8; N];
    let n = t.len().min(N.saturating_sub(1));
    if let (Some(d), Some(s)) = (o.get_mut(..n), t.get(..n)) {
        d.copy_from_slice(s);
    }
    o
}

fn chan_c(c: &ChanRec) -> SbxCpChannel {
    SbxCpChannel {
        rx_hz: c.rx_hz,
        tx_hz: c.tx_hz,
        dest_id: c.dest_id,
        lat_e6: c.lat,
        lon_e6: c.lon,
        ch: c.ch,
        nac: c.nac,
        tx_sq_value: c.tx_sq.2,
        rx_sq_value: c.rx_sq.2,
        dest_index: c.dest_index,
        mode: c.mode,
        flags: c.flags,
        code_a: c.code_a,
        code_b: c.code_b,
        dest_kind: c.dest_kind,
        rxgroup: c.rxgroup,
        module: c.module,
        tx_sq_kind: c.tx_sq.0,
        tx_sq_inv: c.tx_sq.1,
        rx_sq_kind: c.rx_sq.0,
        rx_sq_inv: c.rx_sq.1,
        tx_rule: c.tx_rule,
        name: cstr(&c.name),
        dest_text: cstr(&c.dest_text),
        rpt1: cstr(&c.rpt1),
        rpt2: cstr(&c.rpt2),
        comment: cstr(&c.comment),
        site: cstr(&c.site),
    }
}

fn person_c(p: &PersonRec) -> SbxCpPerson {
    SbxCpPerson {
        dmr1: p.dmr[0],
        dmr2: p.dmr[1],
        nxdn: p.nxdn,
        p25: p.p25,
        n_dmr: p.n_dmr,
        call: cstr(&p.call),
        name: cstr(&p.name),
        city: cstr(&p.city),
        state: cstr(&p.state),
        country: cstr(&p.country),
    }
}

fn dest_c(d: &DestRec) -> SbxCpDest {
    SbxCpDest {
        id: d.id,
        port: d.port,
        mode: d.mode,
        kind: d.kind,
        module: d.module,
        name: cstr(&d.name),
        network: cstr(&d.network),
        host: cstr(&d.host),
    }
}

fn zone_c(z: &ZoneRec) -> SbxCpZone {
    SbxCpZone {
        first: z.first,
        n: z.n,
        name: cstr(&z.name),
    }
}

fn site_c(s: &SiteRec) -> SbxCpSite {
    SbxCpSite {
        first: s.first,
        lat_e6: s.lat,
        lon_e6: s.lon,
        n: s.n,
        has_pos: u8::from(s.has_pos),
        call: cstr(&s.call),
    }
}

/// Bytes of work area `sbx_cp_open` needs.
#[no_mangle]
pub extern "C" fn sbx_cp_size() -> u32 {
    work::size::<St>()
}

/// Open CODEPLUG.BIN in `mem` (`len` bytes) through `read`/`ctx`: 0, or
/// SBX_CP_BAD_* (1..5: the file is refused, `mem` is left unused), or
/// SBX_CP_NULL / SBX_CP_SMALL for the work area. The CRC is not read
/// here: see `sbx_cp_verify`.
///
/// # Safety
/// `mem` is null or `len` writable bytes owned by the caller until
/// `sbx_cp_done`; `read` takes `ctx` and writes at most 512 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_open(
    mem: *mut c_void,
    len: u32,
    read: SbxCpRead,
    ctx: *mut c_void,
) -> c_int {
    let r = match Reader::open(CSource { read, ctx }) {
        Ok(r) => r,
        Err(b) => return b as c_int,
    };
    // SAFETY: as the caller promises.
    unsafe { work::place::<St>(mem, len, TAG, |p| p.write(St { r })) }
}

/// # Safety
/// `mem` is null or a work area given to `sbx_cp_open`.
unsafe fn st<'a>(mem: *mut c_void) -> Option<&'a mut St> {
    // SAFETY: as the caller promises.
    unsafe { work::get::<St>(mem, TAG) }
}

/// Read every block and check the CRC: 0, or SBX_CP_BAD_READ / _CRC, or -1
/// for a work area not open.
///
/// # Safety
/// `mem` is null or a work area given to `sbx_cp_open`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_verify(mem: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    match unsafe { st(mem) } {
        Some(s) => s.r.verify().map_or_else(|b| b as c_int, |()| 0),
        None => -1,
    }
}

/// Mark the work area unused.
///
/// # Safety
/// `mem` is null or a work area given to `sbx_cp_open`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_done(mem: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<St>(mem, TAG) }
}

/// Records in section `section` (SBX_CP_S_*); 0 if not open.
///
/// # Safety
/// `mem` is null or a work area given to `sbx_cp_open`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_count(mem: *mut c_void, section: u32) -> u32 {
    // SAFETY: as the caller promises.
    unsafe { st(mem) }.map_or(0, |s| s.r.count(section as usize))
}

/// Blocks read since open.
///
/// # Safety
/// `mem` is null or a work area given to `sbx_cp_open`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_reads(mem: *mut c_void) -> u32 {
    // SAFETY: as the caller promises.
    unsafe { st(mem) }.map_or(0, |s| s.r.reads)
}

/// Write `v` to `out` if it is not null.
///
/// # Safety
/// `out` is null or points to a writable T.
unsafe fn put<T>(out: *mut T, v: T) {
    if !out.is_null() {
        // SAFETY: as the caller promises.
        unsafe { out.write(v) };
    }
}

/// 1 found (written to `out`), 0 not found, -SBX_CP_BAD_* on a read or
/// file fault, -9 for a work area not open.
fn found<T, U>(
    r: Result<Option<T>, codeplug::reader::Bad>,
    out: *mut U,
    f: impl FnOnce(&T) -> U,
) -> c_int {
    match r {
        Ok(Some(v)) => {
            // SAFETY: every caller passes the pointer its own caller gave
            // for a U (or null).
            unsafe { put(out, f(&v)) };
            1
        }
        Ok(None) => 0,
        Err(b) => -(b as c_int),
    }
}

const NOT_OPEN: c_int = -9;

/// The channel numbered `ch`.
///
/// # Safety
/// `mem` as above; `out` null or a writable `struct sbx_cp_channel`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_channel(
    mem: *mut c_void,
    ch: u16,
    out: *mut SbxCpChannel,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { st(mem) }) else {
        return NOT_OPEN;
    };
    found(s.r.channel(ch), out, chan_c)
}

/// Channel `i` in number order (0 .. count).
///
/// # Safety
/// As `sbx_cp_channel`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_channel_at(
    mem: *mut c_void,
    i: u32,
    out: *mut SbxCpChannel,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { st(mem) }) else {
        return NOT_OPEN;
    };
    if i >= s.r.count(compile::S_CHANNELS) {
        return 0;
    }
    found(s.r.channel_at(i).map(Some), out, chan_c)
}

/// Zone `i` (0 .. count).
///
/// # Safety
/// `mem` as above; `out` null or a writable `struct sbx_cp_zone`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_zone(mem: *mut c_void, i: u32, out: *mut SbxCpZone) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { st(mem) }) else {
        return NOT_OPEN;
    };
    if i >= s.r.count(compile::S_ZONES) {
        return 0;
    }
    found(s.r.zone(i).map(Some), out, zone_c)
}

/// The `k`th channel number of a zone `sbx_cp_zone` gave: the number, or
/// a negative value.
///
/// # Safety
/// `mem` as above; `z` a zone `sbx_cp_zone` wrote.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_zone_channel(
    mem: *mut c_void,
    z: *const SbxCpZone,
    k: u16,
) -> c_int {
    // SAFETY: as the caller promises.
    let (Some(s), Some(z)) = (unsafe { st(mem) }, unsafe { z.as_ref() }) else {
        return NOT_OPEN;
    };
    let zr = ZoneRec {
        name: [0; 16],
        first: z.first,
        n: z.n,
    };
    s.r.zone_channel(&zr, k)
        .map_or_else(|b| -(b as c_int), c_int::from)
}

/// A destination by mode (RADIO_*), kind (SBX_CP_KIND_*) and ID: the name
/// to show for a heard talk group.
///
/// # Safety
/// `mem` as above; `out` null or a writable `struct sbx_cp_dest`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_dest(
    mem: *mut c_void,
    mode: u8,
    kind: u8,
    id: u32,
    out: *mut SbxCpDest,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { st(mem) }) else {
        return NOT_OPEN;
    };
    found(s.r.dest(mode, kind, id), out, dest_c)
}

/// The station heard with ID `id` of `kind` (SBX_CP_ID_DMR, _NXDN, _P25).
///
/// # Safety
/// `mem` as above; `out` null or a writable `struct sbx_cp_person`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_person_by_id(
    mem: *mut c_void,
    kind: u8,
    id: u32,
    out: *mut SbxCpPerson,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { st(mem) }) else {
        return NOT_OPEN;
    };
    found(s.r.person_by_id(kind, id), out, person_c)
}

/// The bytes of a C string, at most `max` (None for a null pointer or a
/// longer string).
///
/// # Safety
/// `p` is null or a NUL-terminated string.
unsafe fn call_bytes<'a>(p: *const c_char, max: usize) -> Option<&'a [u8]> {
    if p.is_null() {
        return None;
    }
    let mut n = 0usize;
    // SAFETY: the string is NUL-terminated; reading stops at the NUL or
    // one past `max`.
    while n <= max && unsafe { *p.add(n) } != 0 {
        n += 1;
    }
    if n > max {
        return None;
    }
    // SAFETY: n bytes before the NUL were read above.
    Some(unsafe { core::slice::from_raw_parts(p.cast::<u8>(), n) })
}

/// The station with callsign `call` exactly (upper case).
///
/// # Safety
/// `mem` as above; `call` a NUL-terminated string; `out` null or a
/// writable `struct sbx_cp_person`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_person_by_call(
    mem: *mut c_void,
    call: *const c_char,
    out: *mut SbxCpPerson,
) -> c_int {
    // SAFETY: as the caller promises.
    let (Some(s), Some(c)) = (unsafe { st(mem) }, unsafe { call_bytes(call, 10) }) else {
        return 0;
    };
    found(s.r.person_by_call(c), out, person_c)
}

/// Stations whose callsign starts with `prefix` (upper case), in callsign
/// order, skipping `skip`: up to `max` written to `out`. The number written,
/// or a negative value.
///
/// # Safety
/// `mem` as above; `prefix` a NUL-terminated string; `out` `max` writable
/// `struct sbx_cp_person`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_people_by_call(
    mem: *mut c_void,
    prefix: *const c_char,
    skip: u32,
    out: *mut SbxCpPerson,
    max: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    let (Some(s), Some(p)) = (unsafe { st(mem) }, unsafe { call_bytes(prefix, 10) }) else {
        return 0;
    };
    if out.is_null() {
        return 0;
    }
    let mut buf = [PersonRec::default(); 8];
    let mut got = 0u32;
    while got < max {
        let want = ((max - got) as usize).min(buf.len());
        let n = match s.r.people_by_call(p, skip + got, &mut buf[..want]) {
            Ok(n) => n,
            Err(b) => return -(b as c_int),
        };
        for v in buf.iter().take(n) {
            // SAFETY: got < max, inside the caller's array.
            unsafe { out.add(got as usize).write(person_c(v)) };
            got += 1;
        }
        if n < want {
            break;
        }
    }
    got as c_int
}

/// The repeater site with callsign `call`: its channels (one per mode it
/// carries) through `sbx_cp_site_channel`.
///
/// # Safety
/// `mem` as above; `call` a NUL-terminated string; `out` null or a
/// writable `struct sbx_cp_site`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_site(
    mem: *mut c_void,
    call: *const c_char,
    out: *mut SbxCpSite,
) -> c_int {
    // SAFETY: as the caller promises.
    let (Some(s), Some(c)) = (unsafe { st(mem) }, unsafe { call_bytes(call, 10) }) else {
        return 0;
    };
    found(s.r.site(c), out, site_c)
}

/// The `k`th channel number of a site `sbx_cp_site` gave, or a negative
/// value.
///
/// # Safety
/// `mem` as above; `site` a site `sbx_cp_site` wrote.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_site_channel(
    mem: *mut c_void,
    site: *const SbxCpSite,
    k: u16,
) -> c_int {
    // SAFETY: as the caller promises.
    let (Some(s), Some(x)) = (unsafe { st(mem) }, unsafe { site.as_ref() }) else {
        return NOT_OPEN;
    };
    let sr = SiteRec {
        first: x.first,
        n: x.n,
        ..SiteRec::default()
    };
    s.r.site_channel(&sr, k)
        .map_or_else(|b| -(b as c_int), c_int::from)
}

/// The channels with a position nearest (`lat_e6`, `lon_e6`), millionths
/// of a degree, searching `ring` 1-degree squares around (0..3): nearest
/// first, up to `max` (at most 32). The number written, or a negative
/// value.
///
/// # Safety
/// `mem` as above; `out` `max` writable `struct sbx_cp_near`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cp_near(
    mem: *mut c_void,
    lat_e6: i32,
    lon_e6: i32,
    ring: i32,
    out: *mut SbxCpNear,
    max: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { st(mem) }) else {
        return NOT_OPEN;
    };
    if out.is_null() {
        return 0;
    }
    let mut buf = [Near::default(); 32];
    let want = (max as usize).min(buf.len());
    match s.r.near(lat_e6, lon_e6, ring, &mut buf[..want]) {
        Ok(n) => {
            for (i, v) in buf.iter().take(n).enumerate() {
                // SAFETY: i < n <= max, inside the caller's array.
                unsafe { out.add(i).write(SbxCpNear { km: v.km, ch: v.ch }) };
            }
            n as c_int
        }
        Err(b) => -(b as c_int),
    }
}

static BAD_TEXT: [&[u8]; 6] = [
    b"ok\0",
    b"card read error\0",
    b"not a code plug file\0",
    b"code plug from a newer builder\0",
    b"code plug damaged (sizes)\0",
    b"code plug damaged (CRC)\0",
];

/// The text for an SBX_CP_BAD_* code (or its negative), for the screen.
#[no_mangle]
pub extern "C" fn sbx_cp_bad_text(code: c_int) -> *const c_char {
    let i = code.unsigned_abs() as usize;
    BAD_TEXT.get(i).copied().unwrap_or(b"?\0").as_ptr().cast()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn texts_match_the_reader() {
        use codeplug::reader::Bad;
        for b in [Bad::Read, Bad::Magic, Bad::Version, Bad::Geometry, Bad::Crc] {
            let t = BAD_TEXT[b as usize];
            assert_eq!(&t[..t.len() - 1], b.text().as_bytes());
        }
    }
}
