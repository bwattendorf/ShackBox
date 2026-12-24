//! C interface for the start-up SD-card self-test (see
//! `include/shackbox_cardcheck.h` and the `cardcheck` crate).
//!
//! The firmware owns the FAT file system and the card I/O. It makes one
//! scratch file in free space, asks [`sbx_cardck_plan`] where to probe,
//! writes [`sbx_cardck_fill`]'s pattern at each offset, reads each back and
//! classifies it with [`sbx_cardck_read`], feeds the results to a
//! [`SbxCardck`] with [`sbx_cardck_observe`], and reads the verdict with
//! [`sbx_cardck_verdict`]. [`sbx_cardck_fat32`] does the FAT32 geometry and
//! free-space from the boot and FSInfo sectors. Integers and pointers only.

use cardcheck::fat32;
use cardcheck::plan::MAX_PROBES;
use cardcheck::{Checker, Plan, Reading, Verdict};
use core::ffi::c_int;

/// Reading codes returned by [`sbx_cardck_read`].
pub const SBX_CARDCK_MATCH: c_int = 0;
pub const SBX_CARDCK_ALIASED: c_int = 1;
pub const SBX_CARDCK_CORRUPT: c_int = 2;
pub const SBX_CARDCK_FOREIGN: c_int = 3;

/// Verdict codes returned by [`sbx_cardck_verdict`].
pub const SBX_CARDCK_HEALTHY: c_int = 0;
pub const SBX_CARDCK_FAKE: c_int = 1;
pub const SBX_CARDCK_BAD: c_int = 2;
pub const SBX_CARDCK_INCOMPLETE: c_int = 3;

/// Fill `buf` (`len` bytes) with the probe pattern for `offset` in run
/// `run_seed`. 0, or -1 for NULL or negative `len`.
///
/// # Safety
/// `buf` points to `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_cardck_fill(
    offset: u64,
    run_seed: u32,
    buf: *mut u8,
    len: c_int,
) -> c_int {
    if buf.is_null() || len < 0 {
        return -1;
    }
    let s = unsafe { core::slice::from_raw_parts_mut(buf, len as usize) };
    cardcheck::fill_block(offset, run_seed, s);
    0
}

/// Classify a block read back from `offset` in run `run_seed`. Returns one
/// of `SBX_CARDCK_MATCH/ALIASED/CORRUPT/FOREIGN`, or -1 for NULL/negative
/// `len`. For `ALIASED`, `*stored_offset` is the offset whose pattern was
/// found; for `MATCH` it is `offset`; otherwise 0. `stored_offset` may be
/// NULL.
///
/// # Safety
/// `buf` points to `len` readable bytes; `stored_offset` is NULL or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_cardck_read(
    offset: u64,
    run_seed: u32,
    buf: *const u8,
    len: c_int,
    stored_offset: *mut u64,
) -> c_int {
    if buf.is_null() || len < 0 {
        return -1;
    }
    let s = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    let (code, stored) = match cardcheck::read_block(offset, run_seed, s) {
        Reading::Match => (SBX_CARDCK_MATCH, offset),
        Reading::Aliased { stored_offset } => (SBX_CARDCK_ALIASED, stored_offset),
        Reading::Corrupt => (SBX_CARDCK_CORRUPT, 0),
        Reading::Foreign => (SBX_CARDCK_FOREIGN, 0),
    };
    if let Some(p) = unsafe { stored_offset.as_mut() } {
        *p = stored;
    }
    code
}

/// C: `struct sbx_cardck_plan`. Caller-owned; filled by [`sbx_cardck_plan`].
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxCardckPlan {
    pub block: u64,
    pub count: i32,
    pub _pad: i32,
    pub offsets: [u64; MAX_PROBES],
}

impl Default for SbxCardckPlan {
    fn default() -> Self {
        SbxCardckPlan {
            block: 0,
            count: 0,
            _pad: 0,
            offsets: [0; MAX_PROBES],
        }
    }
}

/// Plan up to `max_blocks` probes in a scratch file of `scratch_bytes`,
/// each `block` bytes, into `out`. 0, or -1 for NULL/negative arguments.
///
/// # Safety
/// `out` points to a `struct sbx_cardck_plan`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cardck_plan(
    scratch_bytes: u64,
    block: c_int,
    max_blocks: c_int,
    out: *mut SbxCardckPlan,
) -> c_int {
    if out.is_null() || block < 0 || max_blocks < 0 {
        return -1;
    }
    let p = Plan::new(scratch_bytes, block as u32, max_blocks as u32);
    let mut o = SbxCardckPlan {
        block: p.block(),
        count: p.count() as i32,
        ..SbxCardckPlan::default()
    };
    for i in 0..p.count() {
        if let (Some(dst), Some(off)) = (o.offsets.get_mut(i as usize), p.offset(i)) {
            *dst = off;
        }
    }
    unsafe { *out = o };
    0
}

/// The offset of probe `i`. 0 with `*out` set, or -1 if out of range / NULL.
///
/// # Safety
/// `p` points to a filled `struct sbx_cardck_plan`; `out` is writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_cardck_plan_offset(
    p: *const SbxCardckPlan,
    i: c_int,
    out: *mut u64,
) -> c_int {
    let (Some(p), Some(out)) = (unsafe { p.as_ref() }, unsafe { out.as_mut() }) else {
        return -1;
    };
    if i < 0 || i >= p.count {
        return -1;
    }
    let Some(&off) = p.offsets.get(i as usize) else {
        return -1;
    };
    *out = off;
    0
}

/// Number of probes in the plan (-1 for NULL).
///
/// # Safety
/// `p` is NULL or points to a `struct sbx_cardck_plan`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cardck_plan_count(p: *const SbxCardckPlan) -> c_int {
    match unsafe { p.as_ref() } {
        Some(p) => p.count,
        None => -1,
    }
}

/// Total bytes the firmware will write for the plan (0 for NULL).
///
/// # Safety
/// `p` is NULL or points to a `struct sbx_cardck_plan`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cardck_plan_write_bytes(p: *const SbxCardckPlan) -> u64 {
    match unsafe { p.as_ref() } {
        Some(p) if p.count > 0 => p.block * (p.count as u64),
        _ => 0,
    }
}

/// Number of `u64` words in the opaque [`SbxCardck`] blob. `Checker` is 48
/// bytes (checked by a test), so six words hold it with room to spare.
pub const SBX_CARDCK_WORDS: usize = 6;

/// C: `struct sbx_cardck`. An opaque, caller-owned, 8-byte-aligned blob that
/// holds a [`Checker`]. Initialise it with [`sbx_cardck_init`] before use.
#[repr(C, align(8))]
#[derive(Clone, Copy)]
pub struct SbxCardck {
    _opaque: [u64; SBX_CARDCK_WORDS],
}

/// Start a check expecting `expected` probes of `block` bytes each.
/// 0, or -1 for NULL / bad arguments.
///
/// # Safety
/// `c` points to a `struct sbx_cardck`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cardck_init(c: *mut SbxCardck, expected: c_int, block: u64) -> c_int {
    if c.is_null() || expected < 0 {
        return -1;
    }
    let ck = Checker::new(expected as u32, block);
    unsafe { core::ptr::write(c as *mut Checker, ck) };
    0
}

/// Record one probe's read-back. `reading` is a `SBX_CARDCK_*` reading code
/// from [`sbx_cardck_read`]; `stored_offset` is its out value (ignored
/// unless `reading == SBX_CARDCK_ALIASED`). 0, or -1 for NULL / bad code.
///
/// # Safety
/// `c` points to an initialised `struct sbx_cardck`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cardck_observe(
    c: *mut SbxCardck,
    offset: u64,
    reading: c_int,
    stored_offset: u64,
) -> c_int {
    if c.is_null() {
        return -1;
    }
    let r = match reading {
        SBX_CARDCK_MATCH => Reading::Match,
        SBX_CARDCK_ALIASED => Reading::Aliased { stored_offset },
        SBX_CARDCK_CORRUPT => Reading::Corrupt,
        SBX_CARDCK_FOREIGN => Reading::Foreign,
        _ => return -1,
    };
    let mut ck = unsafe { core::ptr::read(c as *const Checker) };
    ck.observe(offset, r);
    unsafe { core::ptr::write(c as *mut Checker, ck) };
    0
}

/// C: `struct sbx_cardck_result`.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct SbxCardckResult {
    pub verdict: i32,
    pub bad_count: u32,
    pub estimated_real_bytes: u64,
    pub verified_bytes: u64,
    pub first_bad_offset: u64,
}

/// Read the verdict into `out`. Returns the verdict code (one of
/// `SBX_CARDCK_HEALTHY/FAKE/BAD/INCOMPLETE`), or -1 for NULL.
///
/// # Safety
/// `c` points to an initialised `struct sbx_cardck`; `out` is NULL or
/// points to a `struct sbx_cardck_result`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cardck_verdict(
    c: *const SbxCardck,
    out: *mut SbxCardckResult,
) -> c_int {
    if c.is_null() {
        return -1;
    }
    let ck = unsafe { core::ptr::read(c as *const Checker) };
    let mut r = SbxCardckResult::default();
    let code = match ck.verdict() {
        Verdict::Healthy { verified_bytes } => {
            r.verified_bytes = verified_bytes;
            SBX_CARDCK_HEALTHY
        }
        Verdict::FakeCapacity {
            estimated_real_bytes,
            verified_bytes,
        } => {
            r.estimated_real_bytes = estimated_real_bytes;
            r.verified_bytes = verified_bytes;
            SBX_CARDCK_FAKE
        }
        Verdict::BadBlocks {
            count,
            first_offset,
        } => {
            r.bad_count = count;
            r.first_bad_offset = first_offset;
            SBX_CARDCK_BAD
        }
        Verdict::Incomplete => SBX_CARDCK_INCOMPLETE,
    };
    r.verdict = code;
    if let Some(out) = unsafe { out.as_mut() } {
        *out = r;
    }
    code
}

/// C: `struct sbx_cardck_fat`.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct SbxCardckFat {
    pub capacity_bytes: u64,
    pub cluster_bytes: u64,
    pub total_clusters: u64,
    pub data_start_sector: u64,
    pub free_bytes: u64,
    pub bytes_per_sector: u32,
    pub sectors_per_cluster: u32,
    pub reserved_sectors: u32,
    pub num_fats: u32,
    pub fat_sectors: u32,
    pub total_sectors: u32,
    pub root_cluster: u32,
    pub fsinfo_sector: u32,
    /// 1 if `free_bytes` is known, else 0.
    pub has_free: i32,
    pub _pad: i32,
}

fn fat_err_code(e: fat32::FatError) -> c_int {
    use fat32::FatError::*;
    match e {
        Short => 1,
        BadSignature => 2,
        BadBytesPerSector => 3,
        BadSectorsPerCluster => 4,
        BadFatCount => 5,
        NoReservedSectors => 6,
        NotFat32 => 7,
        BadTotals => 8,
        TooFewClusters => 9,
    }
}

/// Parse and sanity-check a FAT32 boot sector (and an optional FSInfo sector
/// for free space) into `out`. 0, or -`SBX_CARDCK_FAT_E_*` on a bad boot
/// sector. A NULL or unreadable FSInfo just leaves `has_free = 0`.
///
/// # Safety
/// `boot512` points to at least 512 readable bytes; `fsinfo512` is NULL or
/// points to at least 512 readable bytes; `out` is NULL or points to a
/// `struct sbx_cardck_fat`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cardck_fat32(
    boot512: *const u8,
    fsinfo512: *const u8,
    out: *mut SbxCardckFat,
) -> c_int {
    if boot512.is_null() {
        return -1;
    }
    let boot = unsafe { core::slice::from_raw_parts(boot512, 512) };
    let g = match fat32::parse_boot_sector(boot) {
        Ok(g) => g,
        Err(e) => return -fat_err_code(e),
    };
    let mut o = SbxCardckFat {
        capacity_bytes: g.capacity_bytes(),
        cluster_bytes: g.cluster_bytes(),
        total_clusters: g.total_clusters,
        data_start_sector: g.data_start_sector(),
        bytes_per_sector: g.bytes_per_sector,
        sectors_per_cluster: g.sectors_per_cluster,
        reserved_sectors: g.reserved_sectors,
        num_fats: g.num_fats,
        fat_sectors: g.fat_sectors,
        total_sectors: g.total_sectors,
        root_cluster: g.root_cluster,
        fsinfo_sector: g.fsinfo_sector,
        ..SbxCardckFat::default()
    };
    if let Some(info) = unsafe { fsinfo512.as_ref() } {
        let fs = unsafe { core::slice::from_raw_parts(info, 512) };
        if let Ok(info) = fat32::parse_fsinfo(fs) {
            if let Some(free) = g.free_bytes(&info) {
                o.free_bytes = free;
                o.has_free = 1;
            }
        }
    }
    if let Some(out) = unsafe { out.as_mut() } {
        *out = o;
    }
    0
}

/// 1 if the volume fits inside a device of `device_total_sectors` real
/// sectors (a FAT that claims more is itself a fake-capacity sign), 0 if it
/// over-claims, -1 for NULL.
///
/// # Safety
/// `f` is NULL or points to a filled `struct sbx_cardck_fat`.
#[no_mangle]
pub unsafe extern "C" fn sbx_cardck_fits_device(
    f: *const SbxCardckFat,
    device_total_sectors: u64,
) -> c_int {
    match unsafe { f.as_ref() } {
        Some(f) => (u64::from(f.total_sectors) <= device_total_sectors) as c_int,
        None => -1,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn opaque_blob_holds_the_checker() {
        assert!(
            core::mem::size_of::<Checker>() <= SBX_CARDCK_WORDS * 8,
            "SbxCardck too small for Checker"
        );
        assert_eq!(core::mem::align_of::<SbxCardck>(), 8);
    }

    #[test]
    fn plan_struct_layout() {
        // u64 + i32 + i32 + [u64;64] = 8 + 8 + 512.
        assert_eq!(
            core::mem::size_of::<SbxCardckPlan>(),
            8 + 8 + MAX_PROBES * 8
        );
    }

    #[test]
    fn fill_then_read_matches_through_c() {
        let mut buf = [0u8; 512];
        unsafe {
            assert_eq!(sbx_cardck_fill(4096, 7, buf.as_mut_ptr(), 512), 0);
            let mut stored = 0u64;
            assert_eq!(
                sbx_cardck_read(4096, 7, buf.as_ptr(), 512, &mut stored),
                SBX_CARDCK_MATCH
            );
            assert_eq!(stored, 4096);
            // read at a different offset -> aliased, stored names the real one
            assert_eq!(
                sbx_cardck_read(0, 7, buf.as_ptr(), 512, &mut stored),
                SBX_CARDCK_ALIASED
            );
            assert_eq!(stored, 4096);
        }
    }

    #[test]
    fn plan_and_checker_round_trip_through_c() {
        let span = 1u64 << 20;
        let mut plan = SbxCardckPlan::default();
        unsafe {
            assert_eq!(sbx_cardck_plan(span, 512, 64, &mut plan), 0);
            assert!(sbx_cardck_plan_count(&plan) > 0);

            let mut ck = SbxCardck {
                _opaque: [0; SBX_CARDCK_WORDS],
            };
            assert_eq!(sbx_cardck_init(&mut ck, plan.count, 512), 0);

            // Feed every probe as a match.
            for i in 0..plan.count {
                let mut off = 0u64;
                assert_eq!(sbx_cardck_plan_offset(&plan, i, &mut off), 0);
                assert_eq!(sbx_cardck_observe(&mut ck, off, SBX_CARDCK_MATCH, 0), 0);
            }
            let mut res = SbxCardckResult::default();
            assert_eq!(sbx_cardck_verdict(&ck, &mut res), SBX_CARDCK_HEALTHY);
            assert_eq!(res.verified_bytes, (plan.count as u64) * 512);
        }
    }

    #[test]
    fn aliased_observation_is_fake_through_c() {
        let mut ck = SbxCardck {
            _opaque: [0; SBX_CARDCK_WORDS],
        };
        unsafe {
            assert_eq!(sbx_cardck_init(&mut ck, 2, 512), 0);
            assert_eq!(sbx_cardck_observe(&mut ck, 0, SBX_CARDCK_ALIASED, 8192), 0);
            assert_eq!(sbx_cardck_observe(&mut ck, 8192, SBX_CARDCK_MATCH, 0), 0);
            let mut res = SbxCardckResult::default();
            assert_eq!(sbx_cardck_verdict(&ck, &mut res), SBX_CARDCK_FAKE);
            assert_eq!(res.estimated_real_bytes, 8192);
        }
    }

    #[test]
    fn fat32_through_c() {
        // Build the same sane card as the crate's fat32 tests.
        let mut b = [0u8; 512];
        b[0x0B..0x0D].copy_from_slice(&512u16.to_le_bytes());
        b[0x0D] = 8;
        b[0x0E..0x10].copy_from_slice(&32u16.to_le_bytes());
        b[0x10] = 2;
        b[0x24..0x28].copy_from_slice(&2048u32.to_le_bytes());
        b[0x20..0x24].copy_from_slice(&2_097_152u32.to_le_bytes());
        b[0x2C..0x30].copy_from_slice(&2u32.to_le_bytes());
        b[510] = 0x55;
        b[511] = 0xAA;
        let mut fat = SbxCardckFat::default();
        unsafe {
            assert_eq!(sbx_cardck_fat32(b.as_ptr(), core::ptr::null(), &mut fat), 0);
            assert_eq!(fat.bytes_per_sector, 512);
            assert_eq!(fat.cluster_bytes, 4096);
            assert_eq!(fat.has_free, 0);
            assert_eq!(sbx_cardck_fits_device(&fat, 2_097_152), 1);
            assert_eq!(sbx_cardck_fits_device(&fat, 1_000_000), 0);
            // Bad signature -> negative.
            b[510] = 0;
            assert!(sbx_cardck_fat32(b.as_ptr(), core::ptr::null(), &mut fat) < 0);
        }
    }
}
