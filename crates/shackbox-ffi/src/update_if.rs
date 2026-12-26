//! C interface for the online update planner (see
//! `include/shackbox_update.h` and docs/UPDATE_MANIFEST.md).
//!
//! The firmware fetches the manifest and the files and does the card
//! actions; this decides and checks. Integers and pointers only; one task.
//!
//! The planner (about 7 kB) is kept in memory the caller lends (from its
//! heap while the update page is open, say), not in a static:
//! `sbx_upd_work_size`, `sbx_upd_work_init`, the `*_in` calls on that
//! memory, `sbx_upd_work_done` (see `work.rs`). A program that calls only
//! these links none of the planner's state.

use crate::work;
use core::ffi::c_void;
use core::mem::MaybeUninit;
use core::ptr::addr_of_mut;
use update::{Channel, Cond, Consent, Kind, MfError, PlanError, Planner, Reason, State, Verdict};

/// What the state is tagged with in the caller's memory ("upd1").
const TAG: u32 = 0x7570_6431;

/// The update state kept in the caller's work area: the planner (once
/// `sbx_upd_init_in` has made it) and the last manifest error line.
struct Upd {
    /// `planner` is made.
    ready: bool,
    line: u16,
    planner: MaybeUninit<Planner>,
}

impl Upd {
    fn pl(&mut self) -> Option<&mut Planner> {
        // SAFETY: ready is set only after init_in made the planner.
        self.ready
            .then(|| unsafe { self.planner.assume_init_mut() })
    }

    fn pl_ref(&self) -> Option<&Planner> {
        // SAFETY: as in pl.
        self.ready
            .then(|| unsafe { self.planner.assume_init_ref() })
    }
}

/// The `Upd` in `work`, if `sbx_upd_work_init` made it there.
///
/// # Safety
/// `work` is null or an area given to `sbx_upd_work_init` (not freed), used
/// by one task; the reference is not kept past the call that asked for it.
unsafe fn g<'a>(work: *mut c_void) -> Option<&'a mut Upd> {
    // SAFETY: as the caller promises.
    unsafe { work::get::<Upd>(work, TAG) }
}

/// Not initialised, a bad work area, or a bad argument.
const E_ARG: i32 = -10;

fn code(e: PlanError) -> (i32, u16) {
    match e {
        PlanError::Busy => (-1, 0),
        PlanError::NoOffer => (-2, 0),
        PlanError::TooOld => (-3, 0),
        PlanError::WrongModel => (-11, 0),
        PlanError::NeedsOlderConsent => (-4, 0),
        PlanError::NeedsChannelConsent => (-5, 0),
        PlanError::LowBattery => (-6, 0),
        PlanError::Transmitting => (-7, 0),
        PlanError::NothingToRollBack => (-8, 0),
        PlanError::Unexpected => (-9, 0),
        PlanError::Manifest(m) => match m {
            MfError::Size => (-20, 0),
            MfError::NoSignature => (-21, 0),
            MfError::Signature => (-22, 0),
            MfError::UnknownFormat => (-23, 0),
            MfError::Format(l) => (-24, l),
            MfError::BadPath(l) => (-25, l),
            MfError::Forbidden(l) => (-26, l),
            MfError::Duplicate(l) => (-27, l),
            MfError::FileCount => (-28, 0),
            MfError::FileSize(l) => (-29, l),
            MfError::BootOta(l) => (-31, l),
        },
    }
}

/// Apply a planner result, storing any manifest error line in `s`.
fn res(s: &mut Upd, r: Result<(), PlanError>) -> i32 {
    match r {
        Ok(()) => 0,
        Err(e) => {
            let (c, l) = code(e);
            s.line = l;
            c
        }
    }
}

fn cond(battery_ok: i32, transmitting: i32) -> Cond {
    Cond {
        battery_ok: battery_ok != 0,
        transmitting: transmitting != 0,
    }
}

/// # Safety
/// `p` is NULL or points to `len` bytes.
unsafe fn bytes<'a>(p: *const u8, len: u32) -> Option<&'a [u8]> {
    if p.is_null() {
        None
    } else {
        // SAFETY: as documented.
        Some(unsafe { core::slice::from_raw_parts(p, len as usize) })
    }
}

/// Copy `s` into `out` (`cap` bytes) with a NUL; false if it does not fit.
fn put_str(s: &[u8], out: &mut [u8]) -> bool {
    let Some(d) = out.get_mut(..s.len()) else {
        return false;
    };
    d.copy_from_slice(s);
    if let Some(z) = out.get_mut(s.len()) {
        *z = 0;
        true
    } else {
        false
    }
}

pub const PATH_CAP: usize = 48;

/// One card action for the firmware (`struct sbx_upd_action`).
#[repr(C)]
pub struct SbxUpdAction {
    pub kind: i32,
    pub index: u32,
    pub size: u32,
    pub path: [u8; PATH_CAP],
    pub path2: [u8; PATH_CAP],
}

/// The release on offer (`struct sbx_upd_info`).
#[repr(C)]
pub struct SbxUpdInfo {
    pub seq: u32,
    pub min_seq: u32,
    pub channel: i32,
    pub verdict: i32,
    pub nfiles: u32,
    pub total: u32,
    pub label: [u8; 36],
}

/// Bytes the caller must lend for the update state (about 7 kB).
#[no_mangle]
pub extern "C" fn sbx_upd_work_size() -> u32 {
    work::size::<Upd>()
}

/// Make the update state in `mem` (`len` bytes, at least
/// `sbx_upd_work_size()`); the planner is not built until `sbx_upd_init_in`.
/// 0, -1 `mem` is NULL, -2 `len` too small.
///
/// # Safety
/// `mem` is null or `len` writable bytes the caller owns until
/// `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_work_init(mem: *mut c_void, len: u32) -> i32 {
    // SAFETY: as documented.
    unsafe {
        work::place::<Upd>(mem, len, TAG, |p| {
            // SAFETY: place gives a pointer into the caller's memory.
            // The planner's 7 kB stay unwritten, never by way of a stack.
            addr_of_mut!((*p).ready).write(false);
            addr_of_mut!((*p).line).write(0);
        })
    }
}

/// Mark `work` unused (later calls with it are refused); the caller may
/// then free the memory.
///
/// # Safety
/// `work` is null or an area given to `sbx_upd_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_work_done(work: *mut c_void) {
    // SAFETY: as documented.
    unsafe { work::done::<Upd>(work, TAG) }
}

/// Start (or restart) the planner in `work`: `keys` points to `nkeys`
/// (1..4) trusted 32-byte release public keys; the running release's
/// number and channel (0 release, 1 beta); the daily automatic check
/// switch (OFF by default); `model`/`model_len` this build's radio model
/// (e.g. "IC-705"), so a release signed for another model is refused (M1).
/// 0, or -10 (also for a model name over 16 bytes: refused, not cut).
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; `keys` points to `nkeys * 32` bytes;
/// `model` is NULL or `model_len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_init_in(
    work: *mut c_void,
    keys: *const u8,
    nkeys: i32,
    installed_seq: u32,
    channel: i32,
    auto_check: i32,
    model: *const u8,
    model_len: u32,
) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    if keys.is_null() || !(1..=update::manifest::MAX_KEYS as i32).contains(&nkeys) {
        return E_ARG;
    }
    // SAFETY: as documented (NULL or model_len bytes).
    let Some(md) = (unsafe { bytes(model, model_len) }) else {
        return E_ARG;
    };
    if md.len() > update::manifest::MODEL_MAX {
        return E_ARG;
    }
    let mut k = [[0u8; 32]; update::manifest::MAX_KEYS];
    // SAFETY: as documented.
    let src = unsafe { core::slice::from_raw_parts(keys, nkeys as usize * 32) };
    for (d, s) in k.iter_mut().zip(src.chunks_exact(32)) {
        d.copy_from_slice(s);
    }
    let ch = if channel == 1 {
        Channel::Beta
    } else {
        Channel::Release
    };
    s.ready = false;
    Planner::init_in(
        &mut s.planner,
        k.get(..nkeys as usize).unwrap_or(&[]),
        md,
        installed_seq,
        ch,
        auto_check != 0,
    );
    s.ready = true;
    s.line = 0;
    0
}

/// 1 if `sig` (64 bytes) is a valid Ed25519 signature by `pk` (32 bytes)
/// over `msg`, else 0. Stateless: no work area.
///
/// # Safety
/// The pointers point to 32, `len` and 64 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_ed25519_verify(
    pk: *const u8,
    msg: *const u8,
    len: u32,
    sig: *const u8,
) -> i32 {
    // SAFETY: as documented.
    let (Some(pk), Some(m), Some(sig)) = (
        unsafe { bytes(pk, 32) },
        unsafe { bytes(msg, len) },
        unsafe { bytes(sig, 64) },
    ) else {
        return 0;
    };
    let (Ok(pk), Ok(sig)) = (<&[u8; 32]>::try_from(pk), <&[u8; 64]>::try_from(sig)) else {
        return 0;
    };
    i32::from(update::ed25519::verify(pk, m, sig))
}

/// The SET switch for the daily check.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_set_auto_in(work: *mut c_void, on: i32) {
    // SAFETY: as documented.
    if let Some(p) = unsafe { g(work) }.and_then(|s| s.pl()) {
        p.set_auto_check(on != 0);
    }
}

/// 1 if an automatic check is due now (switch ON, a day since the last).
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_check_due_in(work: *mut c_void, now_s: u32) -> i32 {
    // SAFETY: as documented.
    unsafe { g(work) }
        .and_then(|s| s.pl_ref())
        .map_or(0, |p| i32::from(p.check_due(now_s)))
}

/// A fetched manifest (and the card's INSTALLD.TXT, or NULL). Returns the
/// verdict (0 newer, 1 same, 2 older, 3 other channel, 4 too old) or an
/// error: -1 busy, -20 size, -21 no signature, -22 bad signature, -23
/// unknown format, -24 format, -25 bad path, -26 forbidden path, -27
/// duplicate, -28 file count, -29 file size (line: sbx_upd_error_line_in).
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; `m` points to `len` bytes; `inst` is
/// NULL or points to `ilen` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_offer_in(
    work: *mut c_void,
    m: *const u8,
    len: u32,
    inst: *const u8,
    ilen: u32,
    now_s: u32,
) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    s.line = 0;
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    // SAFETY: as documented.
    let Some(m) = (unsafe { bytes(m, len) }) else {
        return E_ARG;
    };
    // SAFETY: as documented.
    let inst = unsafe { bytes(inst, ilen) };
    match p.offer(m, inst, now_s) {
        Ok(v) => match v {
            Verdict::Newer => 0,
            Verdict::Same => 1,
            Verdict::Older => 2,
            Verdict::OtherChannel => 3,
            Verdict::TooOld => 4,
        },
        Err(e) => {
            let (c, l) = code(e);
            s.line = l;
            c
        }
    }
}

/// The new build started well: keep it and drop the TRIAL marker (H1).
/// Called by the firmware once a core-program install has run cleanly for
/// a while. 0, or -1 busy, -9 unexpected, -10.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_confirm_in(work: *mut c_void) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    let r = p.confirm();
    res(s, r)
}

/// The manifest line of the last format error (0 if none).
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_error_line_in(work: *mut c_void) -> i32 {
    // SAFETY: as documented.
    unsafe { g(work) }.map_or(0, |s| i32::from(s.line))
}

/// What is on offer. 0, or -2 nothing, -10.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; `out` points to a `struct
/// sbx_upd_info`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_offer_info_in(work: *mut c_void, out: *mut SbxUpdInfo) -> i32 {
    // SAFETY: as documented.
    let Some(p) = (unsafe { g(work) }).and_then(|s| s.pl_ref()) else {
        return E_ARG;
    };
    if out.is_null() {
        return E_ARG;
    }
    let Some(m) = p.offered() else { return -2 };
    let mut label = [0u8; 36];
    put_str(m.label(), &mut label);
    let info = SbxUpdInfo {
        seq: m.seq,
        min_seq: m.min_seq,
        channel: i32::from(m.channel == Channel::Beta),
        verdict: p.verdict() as i32,
        nfiles: m.files().len() as u32,
        total: u32::try_from(m.total()).unwrap_or(u32::MAX),
        label,
    };
    // SAFETY: as documented.
    unsafe { out.write(info) };
    0
}

/// File `i` of the offer: its card path (NUL-terminated, 48 bytes) and
/// size. 0, or -2, -10.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; `path_out` points to 48 bytes,
/// `size_out` to a uint32_t (or NULL).
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_file_info_in(
    work: *mut c_void,
    i: u32,
    path_out: *mut u8,
    size_out: *mut u32,
) -> i32 {
    // SAFETY: as documented.
    let Some(p) = (unsafe { g(work) }).and_then(|s| s.pl_ref()) else {
        return E_ARG;
    };
    let Some(m) = p.offered() else { return -2 };
    let Some(e) = m.files().get(i as usize) else {
        return E_ARG;
    };
    if !path_out.is_null() {
        // SAFETY: as documented.
        put_str(e.path(), unsafe {
            core::slice::from_raw_parts_mut(path_out, PATH_CAP)
        });
    }
    if !size_out.is_null() {
        // SAFETY: as documented.
        unsafe { size_out.write(e.size) };
    }
    0
}

/// The operator's INSTALL (or RETRY) touch. `consent`: bit 0 older or
/// same release agreed, bit 1 other channel agreed. 0, or -1..-7.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_start_in(
    work: *mut c_void,
    battery_ok: i32,
    transmitting: i32,
    consent: i32,
) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    let c = Consent {
        older_or_same: consent & 1 != 0,
        other_channel: consent & 2 != 0,
    };
    let r = p.start(cond(battery_ok, transmitting), c);
    res(s, r)
}

/// The next card action into `out`; returns its kind (0 none: see
/// sbx_upd_state_in).
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; `out` points to a `struct
/// sbx_upd_action`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_next_in(
    work: *mut c_void,
    battery_ok: i32,
    transmitting: i32,
    out: *mut SbxUpdAction,
) -> i32 {
    // SAFETY: as documented.
    let Some(p) = (unsafe { g(work) }).and_then(|s| s.pl()) else {
        return E_ARG;
    };
    if out.is_null() {
        return E_ARG;
    }
    let a = p.next(cond(battery_ok, transmitting));
    let kind = match a.kind {
        Kind::None => 0,
        Kind::Download => 1,
        Kind::Delete => 2,
        Kind::Rename => 3,
        Kind::MoveIfExists => 4,
        Kind::Exists => 5,
        Kind::SavePending => 6,
        Kind::Restart => 7,
        Kind::Verify => 8,
        Kind::Hash => 9,
        Kind::Ours => 10,
        Kind::SaveKept => 11,
        Kind::Copy => 12,
    };
    let mut x = SbxUpdAction {
        kind,
        index: u32::from(a.index),
        size: a.size,
        path: [0; PATH_CAP],
        path2: [0; PATH_CAP],
    };
    put_str(a.path(), &mut x.path);
    put_str(a.path2(), &mut x.path2);
    // SAFETY: as documented.
    unsafe { out.write(x) };
    kind
}

/// The result of the outstanding card action. 0, or -9.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_done_in(work: *mut c_void, ok: i32) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    let r = p.done(ok != 0);
    res(s, r)
}

/// Bytes of the file being downloaded. 0, or -9.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; `d` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_data_in(
    work: *mut c_void,
    d: *const u8,
    len: u32,
    battery_ok: i32,
    transmitting: i32,
) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    // SAFETY: as documented.
    let Some(d) = (unsafe { bytes(d, len) }) else {
        return E_ARG;
    };
    let r = p.data(d, cond(battery_ok, transmitting));
    res(s, r)
}

/// 1 while the download is still wanted.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_is_downloading_in(work: *mut c_void) -> i32 {
    // SAFETY: as documented.
    unsafe { g(work) }
        .and_then(|s| s.pl_ref())
        .map_or(0, |p| i32::from(p.is_downloading()))
}

/// The file's download ended (size and SHA-256 are checked now).
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_file_end_in(work: *mut c_void) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    let r = p.file_end();
    res(s, r)
}

/// The connection or the card write failed during a download.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_download_failed_in(work: *mut c_void) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    let r = p.download_failed();
    res(s, r)
}

/// Bytes read from the card for a SBX_UPD_VERIFY or SBX_UPD_HASH action.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; `d` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_verify_data_in(work: *mut c_void, d: *const u8, len: u32) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    // SAFETY: as documented.
    let Some(d) = (unsafe { bytes(d, len) }) else {
        return E_ARG;
    };
    let r = p.verify_data(d);
    res(s, r)
}

/// 1 while the card read-back of a SBX_UPD_VERIFY or SBX_UPD_HASH action is
/// still wanted.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_is_verifying_in(work: *mut c_void) -> i32 {
    // SAFETY: as documented.
    unsafe { g(work) }
        .and_then(|s| s.pl_ref())
        .map_or(0, |p| i32::from(p.is_verifying()))
}

/// The card read-back ended: check its size and SHA-256 against the signed
/// manifest (H2). A mismatch installs nothing (before the swap) or rolls
/// back (after it).
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_verify_end_in(work: *mut c_void) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    let r = p.verify_end();
    res(s, r)
}

/// The card file could not be read for a SBX_UPD_VERIFY action (the same
/// as a mismatch), a SBX_UPD_HASH or a SBX_UPD_OURS.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_verify_failed_in(work: *mut c_void) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    let r = p.verify_failed();
    res(s, r)
}

/// There is no file at a SBX_UPD_HASH action's path.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_verify_missing_in(work: *mut c_void) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    let r = p.verify_missing();
    res(s, r)
}

/// The text a SBX_UPD_SAVE_KEPT action writes, into `out` (`cap` bytes;
/// SBX_UPD_KEPT_MAX is enough): its length, or -10.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_kept_text_in(work: *mut c_void, out: *mut u8, cap: u32) -> i32 {
    // SAFETY: as documented.
    let Some(p) = (unsafe { g(work) }).and_then(|s| s.pl_ref()) else {
        return E_ARG;
    };
    if out.is_null() {
        return E_ARG;
    }
    // SAFETY: as documented.
    let out = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    p.kept_text(out)
        .and_then(|n| i32::try_from(n).ok())
        .unwrap_or(E_ARG)
}

/// The card's KEPT.TXT, before `sbx_upd_rollback_in`,
/// `sbx_upd_trial_rollback_in` or `sbx_upd_recover_in`. 1 taken, 0 not a
/// whole one (not used), -10.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; `t` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_set_kept_in(work: *mut c_void, t: *const u8, len: u32) -> i32 {
    // SAFETY: as documented.
    let Some(p) = (unsafe { g(work) }).and_then(|s| s.pl()) else {
        return E_ARG;
    };
    // SAFETY: as documented.
    let Some(t) = (unsafe { bytes(t, len) }) else {
        return E_ARG;
    };
    i32::from(p.set_kept(t))
}

/// At a start with TRIAL.TXT (its bytes) on the card: are APP.BIN and
/// DSPPROG.BIN still that release's? Run the actions; then
/// `sbx_upd_reason_in` is 0 yes, 9 no (the owner replaced them: the marks
/// dropped, the files left), 6 a card error. 0, -1, -10, or a manifest
/// error.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; `m` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_trial_check_in(work: *mut c_void, m: *const u8, len: u32) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    // SAFETY: as documented.
    let Some(m) = (unsafe { bytes(m, len) }) else {
        return E_ARG;
    };
    let r = p.trial_check(m);
    res(s, r)
}

/// The operator stopped the download.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_abort_in(work: *mut c_void) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    let r = p.abort();
    res(s, r)
}

/// # Safety
/// As for `sbx_upd_rollback_in`.
unsafe fn go_back(
    work: *mut c_void,
    inst: (*const u8, u32),
    prev: (*const u8, u32),
    c: Cond,
    trial: bool,
) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    // SAFETY: as documented.
    let (i, v) = unsafe { (bytes(inst.0, inst.1), bytes(prev.0, prev.1)) };
    let Some(i) = i else { return -8 };
    let v = v.unwrap_or(&[]);
    let r = if trial {
        p.trial_rollback(i, v, c)
    } else {
        p.rollback(i, v, c)
    };
    res(s, r)
}

/// Go back to the previous release: the card's INSTALLD.TXT and
/// PREVIOUS.TXT (or NULL: then KEPT.TXT must have been given to
/// `sbx_upd_set_kept_in`). 0, or -1, -6, -7, -8, -11.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; the pointers are NULL or point to
/// `ilen` and `plen` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_rollback_in(
    work: *mut c_void,
    inst: *const u8,
    ilen: u32,
    prev: *const u8,
    plen: u32,
    battery_ok: i32,
    transmitting: i32,
) -> i32 {
    let c = cond(battery_ok, transmitting);
    // SAFETY: as documented.
    unsafe { go_back(work, (inst, ilen), (prev, plen), c, false) }
}

/// The same, by itself: the release on trial did not start well. Files
/// the owner has replaced by hand since are left.
///
/// # Safety
/// As for `sbx_upd_rollback_in`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_trial_rollback_in(
    work: *mut c_void,
    inst: *const u8,
    ilen: u32,
    prev: *const u8,
    plen: u32,
    battery_ok: i32,
    transmitting: i32,
) -> i32 {
    let c = cond(battery_ok, transmitting);
    // SAFETY: as documented.
    unsafe { go_back(work, (inst, ilen), (prev, plen), c, true) }
}

/// At start, when PENDING.TXT is on the card: undo the cut-off swap.
/// `inst` and `prev` are INSTALLD.TXT and PREVIOUS.TXT, or NULL.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; the pointers are NULL or point to
/// their lengths in bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_recover_in(
    work: *mut c_void,
    pend: *const u8,
    plen: u32,
    inst: *const u8,
    ilen: u32,
    prev: *const u8,
    prevlen: u32,
) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return E_ARG;
    };
    let Some(p) = s.pl() else {
        return E_ARG;
    };
    // SAFETY: as documented.
    let Some(pd) = (unsafe { bytes(pend, plen) }) else {
        return E_ARG;
    };
    // SAFETY: as documented.
    let (i, v) = unsafe { (bytes(inst, ilen), bytes(prev, prevlen)) };
    let r = p.recover(pd, i, v);
    res(s, r)
}

/// 0 idle, 1 offer, 2 busy, 3 failed, 4 done (restart), 5 rolled back,
/// 6 broken (copy the card with a card reader), -10.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_state_in(work: *mut c_void) -> i32 {
    // SAFETY: as documented.
    (unsafe { g(work) })
        .and_then(|s| s.pl_ref())
        .map_or(E_ARG, |p| match p.state() {
            State::Idle => 0,
            State::Offer => 1,
            State::Busy => 2,
            State::Failed => 3,
            State::Done => 4,
            State::RolledBack => 5,
            State::Broken => 6,
        })
}

/// 0 none, 1 bad hash, 2 too long, 3 cut, 4 low battery, 5 transmitting,
/// 6 card error, 7 aborted, 8 not restorable, 9 the owner replaced the
/// files by hand (left as they are), 10 mended, but a file of the new
/// release may be left (nothing said what was there before).
///
/// # Safety
/// `work` as for `sbx_upd_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_reason_in(work: *mut c_void) -> i32 {
    // SAFETY: as documented.
    (unsafe { g(work) })
        .and_then(|s| s.pl_ref())
        .map_or(0, |p| match p.reason() {
            Reason::None => 0,
            Reason::BadHash => 1,
            Reason::TooLong => 2,
            Reason::Cut => 3,
            Reason::LowBattery => 4,
            Reason::Transmitting => 5,
            Reason::CardError => 6,
            Reason::Aborted => 7,
            Reason::NotRestorable => 8,
            Reason::Replaced => 9,
            Reason::Leftover => 10,
        })
}

/// Bytes checked so far and in all.
///
/// # Safety
/// `work` as for `sbx_upd_work_done`; the pointers are NULL or point to
/// uint32_t.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_progress_in(work: *mut c_void, done: *mut u32, total: *mut u32) {
    // SAFETY: as documented.
    let (d, t) = (unsafe { g(work) })
        .and_then(|s| s.pl_ref())
        .map_or((0, 0), |p| p.progress());
    if !done.is_null() {
        // SAFETY: as documented.
        unsafe { done.write(u32::try_from(d).unwrap_or(u32::MAX)) };
    }
    if !total.is_null() {
        // SAFETY: as documented.
        unsafe { total.write(u32::try_from(t).unwrap_or(u32::MAX)) };
    }
}
