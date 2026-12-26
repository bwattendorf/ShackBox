//! C interface for the award-rules engine (see `include/shackbox_needed.h`).
//!
//! The store lives in memory the caller lends (`sbx_needed_work_*`), about
//! 38 kB; there is no static state. A contact is the same `SbxAwardQso` the
//! awards interface uses, wrapped in [`SbxNeededContact`] with the few extra
//! things the rules need (cross-band, cross-mode, our position). The 32
//! award variants fit in a `u32` on-mask. Integers, pointers and bytes
//! only; one task. Nothing here transmits.

use core::ffi::{c_char, c_int, c_void};

use needed::evaluate::{AwardStatus, Candidate, Flag, On};
use needed::store::Needed;
use needed::{classify, Award, AwardQso, Contact, Credit, Loc, Reason};

use crate::awards_if::{out_buf, to_qso, SbxAwardQso};
use crate::work;

const TAG: u32 = 0x4e45_4431; // "NED1"

/// Returned by the store calls for a `work` not made by
/// `sbx_needed_work_init`.
pub const SBX_NEEDED_BAD_WORK: c_int = -9;

/// A contact to classify or evaluate: a QSO plus what one QSO cannot carry.
#[repr(C)]
pub struct SbxNeededContact {
    pub qso: SbxAwardQso,
    /// Non-zero: the QSO used different bands each way.
    pub cross_band: c_int,
    /// Non-zero: we and they used different modes.
    pub cross_mode: c_int,
    /// Our operating position (microdegrees); `here_known` non-zero to use.
    pub here_lat_e6: i32,
    pub here_lon_e6: i32,
    pub here_known: c_int,
    /// Our award home/reference position.
    pub home_lat_e6: i32,
    pub home_lon_e6: i32,
    pub home_known: c_int,
    /// Their continent, "EU" (WAC); empty when not known.
    pub cont: [c_char; 3],
}

/// # Safety
/// `c` is null or a filled-in contact; the QSO's strings outlive the call.
unsafe fn build<'a>(c: *const SbxNeededContact, q: &'a mut AwardQso) -> Option<Contact<'a>> {
    // SAFETY: as the caller promises.
    let c = unsafe { c.as_ref()? };
    // SAFETY: the QSO's pointers are the caller's NUL-terminated strings.
    *q = unsafe { to_qso(&c.qso) };
    if c.cont[0] != 0 && c.cont[1] != 0 {
        q.cont.set_upper(&[c.cont[0] as u8, c.cont[1] as u8]);
    }
    let here = if c.here_known != 0 {
        Loc::at(c.here_lat_e6, c.here_lon_e6)
    } else {
        Loc::new()
    };
    let home = if c.home_known != 0 {
        Loc::at(c.home_lat_e6, c.home_lon_e6)
    } else {
        Loc::new()
    };
    Some(Contact {
        q,
        cross_band: c.cross_band != 0,
        cross_mode: c.cross_mode != 0,
        here,
        home,
    })
}

fn want_of(want: c_int) -> Credit {
    if want != 0 {
        Credit::Confirmed
    } else {
        Credit::Worked
    }
}

/// # Safety
/// `work` is null or an area given to `sbx_needed_work_init`; one task.
unsafe fn on<R>(work: *mut c_void, bad: R, f: impl FnOnce(&mut Needed) -> R) -> R {
    // SAFETY: as the caller promises.
    match unsafe { work::get::<Needed>(work, TAG) } {
        Some(s) => f(s),
        None => bad,
    }
}

/// Classify a contact against an award variant (0..`sbx_needed_award_count`).
/// Returns the reason code: 0 if it counts, else one of the stable reason
/// numbers. `want` non-zero asks about a confirmed credit. A bad award
/// index or null contact returns [`Reason::BadContact`]'s code.
///
/// # Safety
/// `c` is null or a filled-in contact.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_classify(
    c: *const SbxNeededContact,
    award: u32,
    want: c_int,
) -> c_int {
    let mut q = AwardQso::new();
    // SAFETY: as the caller promises.
    let Some(ct) = (unsafe { build(c, &mut q) }) else {
        return Reason::BadContact.code() as c_int;
    };
    let Some(a) = Award::from_index(award as usize) else {
        return Reason::BadContact.code() as c_int;
    };
    classify(&ct, a.rule(), want_of(want)).reason().code() as c_int
}

/// The size of memory to lend the store.
#[no_mangle]
pub extern "C" fn sbx_needed_work_size() -> u32 {
    work::size::<Needed>()
}

/// Make an empty store in the lent memory.
///
/// # Safety
/// `mem` is null or `len` writable bytes owned until `sbx_needed_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: as the caller promises; all zero is an empty store (integers
    // and a false), and written so it takes no 40 kB of the task's stack.
    unsafe { work::place::<Needed>(mem, len, TAG, |p| p.write_bytes(0, 1)) }
}

/// Mark the lent memory unused.
///
/// # Safety
/// `work` is null or memory given to `sbx_needed_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<Needed>(work, TAG) }
}

/// Forget everything in the store.
///
/// # Safety
/// `work` is a store area; one task.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_clear(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { on(work, (), |s| s.clear()) }
}

/// Set / read the log id the store is good through.
///
/// # Safety
/// `work` is a store area; one task.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_set_log_id(work: *mut c_void, id: u32) {
    // SAFETY: as the caller promises.
    unsafe { on(work, (), |s| s.log_id = id) }
}

/// # Safety
/// `work` is a store area; one task.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_log_id(work: *mut c_void) -> u32 {
    // SAFETY: as the caller promises.
    unsafe { on(work, 0, |s| s.log_id) }
}

/// Set / read the caller's check value of that log (saved with the store).
///
/// # Safety
/// `work` is a store area; one task.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_set_log_sum(work: *mut c_void, sum: u32) {
    // SAFETY: as the caller promises.
    unsafe { on(work, (), |s| s.log_sum = sum) }
}

/// # Safety
/// `work` is a store area; one task.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_log_sum(work: *mut c_void) -> u32 {
    // SAFETY: as the caller promises.
    unsafe { on(work, 0, |s| s.log_sum) }
}

/// The lists that ran out of room, a bit each (0 none): VUCC grids, FFMA
/// grids, references, IOTA, prefixes. A full list never says "new".
///
/// # Safety
/// `work` is a store area; one task.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_full(work: *mut c_void) -> u32 {
    // SAFETY: as the caller promises.
    unsafe { on(work, 0, |s| s.full as u32) }
}

/// Fold a contact into the store (every award it counts for). Call once per
/// contact, in log order.
///
/// # Safety
/// `work` is a store area; `c` is null or a filled-in contact.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_add(work: *mut c_void, c: *const SbxNeededContact) -> c_int {
    let mut q = AwardQso::new();
    // SAFETY: as the caller promises.
    unsafe {
        on(work, SBX_NEEDED_BAD_WORK, |s| match build(c, &mut q) {
            Some(ct) => {
                s.add(&ct);
                0
            }
            None => -1,
        })
    }
}

/// Where a contact stands for one award. 0 does-not-count, 1 new, 2 new on
/// band, 3 new on mode, 4 new on band and mode, 5 worked not confirmed, 6
/// confirmed. A bad award or null contact gives -1.
///
/// # Safety
/// `work` is a store area; `c` is null or a filled-in contact.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_status(
    work: *mut c_void,
    c: *const SbxNeededContact,
    award: u32,
) -> c_int {
    let mut q = AwardQso::new();
    // SAFETY: as the caller promises.
    unsafe {
        on(work, SBX_NEEDED_BAD_WORK, |s| {
            let (Some(ct), Some(a)) = (build(c, &mut q), Award::from_index(award as usize)) else {
                return -1;
            };
            match s.status(&ct, a) {
                AwardStatus::DoesNotCount(_) => 0,
                AwardStatus::New => 1,
                AwardStatus::NewOnBand => 2,
                AwardStatus::NewOnMode => 3,
                AwardStatus::NewOnBandAndMode => 4,
                AwardStatus::WorkedNotConfirmed => 5,
                AwardStatus::Confirmed => 6,
            }
        })
    }
}

/// Evaluate a candidate against the awards in `on_mask`. Writes the one
/// flag (see [`Flag`], a small number) to `*out_flag`, how many more apply
/// to `*out_more`, and the count of possibly-new states to `*out_maybe`.
/// `maybe_states` is a comma-separated list of two-letter state codes, used
/// only when `state_sure` is 0. Returns 0, or -1 on a bad contact.
///
/// # Safety
/// `work` is a store area; `c` and `maybe_states` are null or valid; the
/// three out pointers are null or writable.
#[no_mangle]
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn sbx_needed_evaluate(
    work: *mut c_void,
    c: *const SbxNeededContact,
    on_mask: u32,
    state_sure: c_int,
    maybe_states: *const c_char,
    wanted: c_int,
    out_flag: *mut u32,
    out_more: *mut u32,
    out_maybe: *mut u32,
) -> c_int {
    let mut q = AwardQso::new();
    // SAFETY: the caller passes a NUL-terminated string or null.
    let text = unsafe { crate::awards_if::text(maybe_states) };
    let mut states = [[0u8; 2]; 16];
    let mut n = 0;
    for seg in text.split(|&b| b == b',') {
        let s = trim(seg);
        if s.len() == 2 && n < states.len() {
            states[n] = [s[0].to_ascii_uppercase(), s[1].to_ascii_uppercase()];
            n += 1;
        }
    }
    // SAFETY: as the caller promises.
    unsafe {
        on(work, -1, |s| {
            let Some(ct) = build(c, &mut q) else {
                return -1;
            };
            let cand = Candidate {
                c: ct,
                state_sure: state_sure != 0,
                maybe_states: &states[..n],
                wanted: wanted != 0,
            };
            let out = s.evaluate(&cand, &On::from_mask(on_mask));
            put_u32(out_flag, out.flag as u32);
            put_u32(out_more, out.more as u32);
            put_u32(out_maybe, out.maybe_states as u32);
            0
        })
    }
}

/// Read an AWARDS.TXT file; returns the on-mask (bit per award index).
///
/// # Safety
/// `text` is null or `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_read_awards(text: *const u8, len: u32) -> u32 {
    // SAFETY: as the caller promises.
    let bytes = unsafe { crate::awards_if::bytes(text, len) };
    needed::awardsfile::read(bytes).to_mask()
}

/// The most bytes `sbx_needed_save` can write.
#[no_mangle]
pub extern "C" fn sbx_needed_max_bytes() -> u32 {
    Needed::max_bytes() as u32
}

/// Save the store into `out` (`cap` bytes); returns the length or -1 if it
/// does not fit, [`SBX_NEEDED_BAD_WORK`] for a bad area.
///
/// # Safety
/// `work` is a store area; `out` is null or `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_save(work: *mut c_void, out: *mut u8, cap: u32) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, SBX_NEEDED_BAD_WORK, |s| {
            if out.is_null() {
                return -1;
            }
            let buf = core::slice::from_raw_parts_mut(out, cap as usize);
            match s.save(buf) {
                Some(n) => n as c_int,
                None => -1,
            }
        })
    }
}

/// Replace the store from `bytes`; returns 1 on success, 0 if refused
/// (bad magic, version, length or CRC; the store is left unchanged).
///
/// # Safety
/// `work` is a store area; `bytes` is null or `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_load(work: *mut c_void, bytes: *const u8, len: u32) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, SBX_NEEDED_BAD_WORK, |s| {
            if bytes.is_null() {
                return 0;
            }
            let buf = core::slice::from_raw_parts(bytes, len as usize);
            s.load(buf) as c_int
        })
    }
}

/// The number of award variants.
#[no_mangle]
pub extern "C" fn sbx_needed_award_count() -> u32 {
    needed::AWARDS as u32
}

/// 1 if the award's rules were checked against the sponsor, 0 if strict
/// defaults, -1 for a bad index.
#[no_mangle]
pub extern "C" fn sbx_needed_award_checked(award: u32) -> c_int {
    match Award::from_index(award as usize) {
        Some(a) => a.rule().checked as c_int,
        None => -1,
    }
}

/// Copy the English text of a reason code into `out` (`cap` bytes, always
/// NUL-terminated). Returns the text length, or -1 for a null buffer.
///
/// # Safety
/// `out` is null or `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_needed_reason_text(code: u32, out: *mut u8, cap: u32) -> c_int {
    let text = reason_of(code).text().as_bytes();
    if out.is_null() {
        return -1;
    }
    // SAFETY: as the caller promises.
    let buf = unsafe { out_buf(out, cap) };
    if let Some((last, body)) = buf.split_last_mut() {
        let n = text.len().min(body.len());
        body[..n].copy_from_slice(&text[..n]);
        *last = 0;
    }
    text.len() as c_int
}

fn reason_of(code: u32) -> Reason {
    [
        Reason::None,
        Reason::ViaRepeater,
        Reason::ViaLink,
        Reason::DigitalVoiceIsPhone,
        Reason::SixtyMeters,
        Reason::SatelliteOnlyForSatAward,
        Reason::Hf,
        Reason::BandNotInAward,
        Reason::BeforeFirstDay,
        Reason::AfterLastDay,
        Reason::ConfirmNotAccepted,
        Reason::OutsideLocationCircle,
        Reason::ShipOrAircraft,
        Reason::CrossBand,
        Reason::CrossMode,
        Reason::StateNotKnown,
        Reason::NotThisUnit,
        Reason::ModeNotInAward,
        Reason::BadContact,
    ]
    .into_iter()
    .find(|r| r.code() as u32 == code)
    .unwrap_or(Reason::None)
}

/// # Safety
/// `p` is null or writable.
unsafe fn put_u32(p: *mut u32, v: u32) {
    if !p.is_null() {
        // SAFETY: as the caller promises.
        unsafe { p.write(v) }
    }
}

fn trim(mut s: &[u8]) -> &[u8] {
    while let [f, rest @ ..] = s {
        if f.is_ascii_whitespace() {
            s = rest;
        } else {
            break;
        }
    }
    while let [rest @ .., l] = s {
        if l.is_ascii_whitespace() {
            s = rest;
        } else {
            break;
        }
    }
    s
}

/// The flag numbers, so a C header can name them (kept in step with [`Flag`]).
pub const SBX_FLAG_NONE: u32 = Flag::None as u32;
pub const SBX_FLAG_NEW_ENTITY: u32 = Flag::NewEntity as u32;
pub const SBX_FLAG_NEW_ZONE: u32 = Flag::NewZone as u32;
pub const SBX_FLAG_NEW_STATE: u32 = Flag::NewState as u32;
pub const SBX_FLAG_NEW_ENTITY_BM: u32 = Flag::NewEntityBandMode as u32;
pub const SBX_FLAG_NEW_STATE_BM: u32 = Flag::NewStateBandMode as u32;
pub const SBX_FLAG_NEW_GRID: u32 = Flag::NewGrid as u32;
pub const SBX_FLAG_NEW_IOTA: u32 = Flag::NewIota as u32;
pub const SBX_FLAG_NEW_REFERENCE: u32 = Flag::NewReference as u32;
pub const SBX_FLAG_NEW_PREFIX: u32 = Flag::NewPrefix as u32;
pub const SBX_FLAG_MAYBE_STATE: u32 = Flag::MaybeState as u32;
pub const SBX_FLAG_WORKED_NOT_CONFIRMED: u32 = Flag::WorkedNotConfirmed as u32;
pub const SBX_FLAG_WANTED_CALL: u32 = Flag::WantedCall as u32;
