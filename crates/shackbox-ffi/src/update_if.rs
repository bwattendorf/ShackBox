//! C interface for the online update planner (see
//! `include/shackbox_update.h` and docs/UPDATE_MANIFEST.md).
//!
//! The firmware fetches the manifest and the files and does the card
//! actions; this decides and checks. Integers and pointers only; one task.

use core::cell::UnsafeCell;
use update::{Channel, Cond, Consent, Kind, MfError, PlanError, Planner, Reason, State, Verdict};

struct Global(UnsafeCell<Option<Planner>>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(None));
static LINE: Global2 = Global2(UnsafeCell::new(0));

struct Global2(UnsafeCell<u16>);
// One task only.
unsafe impl Sync for Global2 {}

fn st() -> &'static mut Option<Planner> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

fn set_line(l: u16) {
    // SAFETY: single task.
    unsafe { *LINE.0.get() = l }
}

/// Not initialised, or a bad argument.
const E_ARG: i32 = -10;

fn code(e: PlanError) -> i32 {
    match e {
        PlanError::Busy => -1,
        PlanError::NoOffer => -2,
        PlanError::TooOld => -3,
        PlanError::NeedsOlderConsent => -4,
        PlanError::NeedsChannelConsent => -5,
        PlanError::LowBattery => -6,
        PlanError::Transmitting => -7,
        PlanError::NothingToRollBack => -8,
        PlanError::Unexpected => -9,
        PlanError::Manifest(m) => {
            let (c, l) = match m {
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
            };
            set_line(l);
            c
        }
    }
}

fn res(r: Result<(), PlanError>) -> i32 {
    match r {
        Ok(()) => 0,
        Err(e) => code(e),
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

/// Start (or restart) the planner: `keys` points to `nkeys` (1..4)
/// trusted 32-byte release public keys; the running release's number and
/// channel (0 release, 1 beta); the daily automatic check switch (OFF by
/// default). 0, or -10.
///
/// # Safety
/// `keys` points to `nkeys * 32` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_init(
    keys: *const u8,
    nkeys: i32,
    installed_seq: u32,
    channel: i32,
    auto_check: i32,
) -> i32 {
    if keys.is_null() || !(1..=update::manifest::MAX_KEYS as i32).contains(&nkeys) {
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
    *st() = Some(Planner::new(
        k.get(..nkeys as usize).unwrap_or(&[]),
        installed_seq,
        ch,
        auto_check != 0,
    ));
    0
}

/// 1 if `sig` (64 bytes) is a valid Ed25519 signature by `pk` (32 bytes)
/// over `msg`, else 0.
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
#[no_mangle]
pub extern "C" fn sbx_upd_set_auto(on: i32) {
    if let Some(p) = st() {
        p.set_auto_check(on != 0);
    }
}

/// 1 if an automatic check is due now (switch ON, a day since the last).
#[no_mangle]
pub extern "C" fn sbx_upd_check_due(now_s: u32) -> i32 {
    st().as_ref().map_or(0, |p| i32::from(p.check_due(now_s)))
}

/// A fetched manifest (and the card's INSTALLD.TXT, or NULL). Returns the
/// verdict (0 newer, 1 same, 2 older, 3 other channel, 4 too old) or an
/// error: -1 busy, -20 size, -21 no signature, -22 bad signature, -23
/// unknown format, -24 format, -25 bad path, -26 forbidden path, -27
/// duplicate, -28 file count, -29 file size (line: sbx_upd_error_line).
///
/// # Safety
/// `m` points to `len` bytes; `inst` is NULL or points to `ilen` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_offer(
    m: *const u8,
    len: u32,
    inst: *const u8,
    ilen: u32,
    now_s: u32,
) -> i32 {
    let Some(p) = st() else { return E_ARG };
    // SAFETY: as documented.
    let Some(m) = (unsafe { bytes(m, len) }) else {
        return E_ARG;
    };
    // SAFETY: as documented.
    let inst = unsafe { bytes(inst, ilen) };
    set_line(0);
    match p.offer(m, inst, now_s) {
        Ok(v) => match v {
            Verdict::Newer => 0,
            Verdict::Same => 1,
            Verdict::Older => 2,
            Verdict::OtherChannel => 3,
            Verdict::TooOld => 4,
        },
        Err(e) => code(e),
    }
}

/// The manifest line of the last format error (0 if none).
#[no_mangle]
pub extern "C" fn sbx_upd_error_line() -> i32 {
    // SAFETY: single task.
    i32::from(unsafe { *LINE.0.get() })
}

/// What is on offer. 0, or -2 nothing, -10.
///
/// # Safety
/// `out` points to a `struct sbx_upd_info`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_offer_info(out: *mut SbxUpdInfo) -> i32 {
    let Some(p) = st() else { return E_ARG };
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
/// `path_out` points to 48 bytes, `size_out` to a uint32_t (or NULL).
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_file_info(i: u32, path_out: *mut u8, size_out: *mut u32) -> i32 {
    let Some(p) = st() else { return E_ARG };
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
#[no_mangle]
pub extern "C" fn sbx_upd_start(battery_ok: i32, transmitting: i32, consent: i32) -> i32 {
    let Some(p) = st() else { return E_ARG };
    let c = Consent {
        older_or_same: consent & 1 != 0,
        other_channel: consent & 2 != 0,
    };
    res(p.start(cond(battery_ok, transmitting), c))
}

/// The next card action into `out`; returns its kind (0 none: see
/// sbx_upd_state).
///
/// # Safety
/// `out` points to a `struct sbx_upd_action`.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_next(
    battery_ok: i32,
    transmitting: i32,
    out: *mut SbxUpdAction,
) -> i32 {
    let Some(p) = st() else { return E_ARG };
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
#[no_mangle]
pub extern "C" fn sbx_upd_done(ok: i32) -> i32 {
    let Some(p) = st() else { return E_ARG };
    res(p.done(ok != 0))
}

/// Bytes of the file being downloaded. 0, or -9.
///
/// # Safety
/// `d` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_data(
    d: *const u8,
    len: u32,
    battery_ok: i32,
    transmitting: i32,
) -> i32 {
    let Some(p) = st() else { return E_ARG };
    // SAFETY: as documented.
    let Some(d) = (unsafe { bytes(d, len) }) else {
        return E_ARG;
    };
    res(p.data(d, cond(battery_ok, transmitting)))
}

/// 1 while the download is still wanted.
#[no_mangle]
pub extern "C" fn sbx_upd_is_downloading() -> i32 {
    st().as_ref().map_or(0, |p| i32::from(p.is_downloading()))
}

/// The file's download ended (size and SHA-256 are checked now).
#[no_mangle]
pub extern "C" fn sbx_upd_file_end() -> i32 {
    let Some(p) = st() else { return E_ARG };
    res(p.file_end())
}

/// The connection or the card write failed during a download.
#[no_mangle]
pub extern "C" fn sbx_upd_download_failed() -> i32 {
    let Some(p) = st() else { return E_ARG };
    res(p.download_failed())
}

/// The operator stopped the download.
#[no_mangle]
pub extern "C" fn sbx_upd_abort() -> i32 {
    let Some(p) = st() else { return E_ARG };
    res(p.abort())
}

/// Go back to the previous release: the card's INSTALLD.TXT and
/// PREVIOUS.TXT. 0, or -1, -6, -7, -8.
///
/// # Safety
/// The pointers point to `ilen` and `plen` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_rollback(
    inst: *const u8,
    ilen: u32,
    prev: *const u8,
    plen: u32,
    battery_ok: i32,
    transmitting: i32,
) -> i32 {
    let Some(p) = st() else { return E_ARG };
    // SAFETY: as documented.
    let (Some(i), Some(v)) = (unsafe { bytes(inst, ilen) }, unsafe { bytes(prev, plen) }) else {
        return -8;
    };
    res(p.rollback(i, v, cond(battery_ok, transmitting)))
}

/// At start, when PENDING.TXT is on the card: undo the cut-off swap.
/// `inst` and `prev` are INSTALLD.TXT and PREVIOUS.TXT, or NULL.
///
/// # Safety
/// The pointers are NULL or point to their lengths in bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_recover(
    pend: *const u8,
    plen: u32,
    inst: *const u8,
    ilen: u32,
    prev: *const u8,
    prevlen: u32,
) -> i32 {
    let Some(p) = st() else { return E_ARG };
    // SAFETY: as documented.
    let Some(pd) = (unsafe { bytes(pend, plen) }) else {
        return E_ARG;
    };
    // SAFETY: as documented.
    let (i, v) = unsafe { (bytes(inst, ilen), bytes(prev, prevlen)) };
    res(p.recover(pd, i, v))
}

/// 0 idle, 1 offer, 2 busy, 3 failed, 4 done (restart), 5 rolled back,
/// 6 broken (copy the card with a card reader), -10.
#[no_mangle]
pub extern "C" fn sbx_upd_state() -> i32 {
    st().as_ref().map_or(E_ARG, |p| match p.state() {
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
/// 6 card error, 7 aborted, 8 not restorable.
#[no_mangle]
pub extern "C" fn sbx_upd_reason() -> i32 {
    st().as_ref().map_or(0, |p| match p.reason() {
        Reason::None => 0,
        Reason::BadHash => 1,
        Reason::TooLong => 2,
        Reason::Cut => 3,
        Reason::LowBattery => 4,
        Reason::Transmitting => 5,
        Reason::CardError => 6,
        Reason::Aborted => 7,
        Reason::NotRestorable => 8,
    })
}

/// Bytes checked so far and in all.
///
/// # Safety
/// The pointers are NULL or point to uint32_t.
#[no_mangle]
pub unsafe extern "C" fn sbx_upd_progress(done: *mut u32, total: *mut u32) {
    let (d, t) = st().as_ref().map_or((0, 0), |p| p.progress());
    if !done.is_null() {
        // SAFETY: as documented.
        unsafe { done.write(u32::try_from(d).unwrap_or(u32::MAX)) };
    }
    if !total.is_null() {
        // SAFETY: as documented.
        unsafe { total.write(u32::try_from(t).unwrap_or(u32::MAX)) };
    }
}
