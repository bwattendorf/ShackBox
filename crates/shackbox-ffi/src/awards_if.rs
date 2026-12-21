//! C interface for award tracking (see `include/shackbox_awards.h`).
//!
//! Everything lives in memory the caller lends (see `work`): the tracker
//! (`sbx_awards_work_size`, about 34 kB on the ARM) and, separately, the index of the
//! prefix table (`sbx_awards_table_size`). The table's text stays in the
//! caller's buffer too, which must be kept unchanged while the table is
//! loaded. No static state. Integers and pointers only; one task.

use core::ffi::{c_char, c_int, c_void, CStr};
use core::mem::{align_of, size_of};

use awards::table::{Entity, Key, LookupError, PrefixTable, TableErrorKind};
use awards::tracker::{Award, Candidate, RadioAwards, Slot, SLOTS};
use awards::{adif, band, entities, AwardQso, ModeGroup, Qso};

use crate::work;

struct St {
    aw: RadioAwards,
    table: Option<PrefixTable<'static>>,
}

const TAG: u32 = 0x4157_4431; // "AWD1"

/// What the `int` functions give for a `work` not made by
/// `sbx_awards_work_init`.
pub const SBX_AWARDS_BAD_WORK: c_int = -9;

/// # Safety
/// `p` points at memory for a `St`.
unsafe fn init(p: *mut St) {
    // SAFETY: all-zero bytes are an empty tracker (tested in the crate);
    // the table field is written whole.
    unsafe {
        core::ptr::write_bytes(core::ptr::addr_of_mut!((*p).aw), 0, 1);
        core::ptr::addr_of_mut!((*p).table).write(None);
    }
}

/// # Safety
/// `work` is null or an area given to `sbx_awards_work_init`; one task.
unsafe fn on<R>(work: *mut c_void, bad: R, f: impl FnOnce(&mut St) -> R) -> R {
    // SAFETY: as the caller promises.
    match unsafe { work::get::<St>(work, TAG) } {
        Some(s) => f(s),
        None => bad,
    }
}

pub(crate) unsafe fn text<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        &[]
    } else {
        // SAFETY: the caller passes a NUL-terminated string.
        unsafe { CStr::from_ptr(p) }.to_bytes()
    }
}

pub(crate) unsafe fn bytes<'a>(p: *const u8, len: u32) -> &'a [u8] {
    if p.is_null() {
        &[]
    } else {
        // SAFETY: the caller passes `len` readable bytes.
        unsafe { core::slice::from_raw_parts(p, len as usize) }
    }
}

pub(crate) unsafe fn out_buf<'a>(p: *mut u8, cap: u32) -> &'a mut [u8] {
    if p.is_null() {
        &mut []
    } else {
        // SAFETY: the caller passes `cap` writable bytes.
        unsafe { core::slice::from_raw_parts_mut(p, cap as usize) }
    }
}

/// Copy `s` into a C buffer with a NUL; its length, or -1 if it does not
/// fit.
pub(crate) unsafe fn put_text(s: &[u8], out: *mut c_char, cap: u32) -> c_int {
    // SAFETY: as the caller of the public function promises.
    let o = unsafe { out_buf(out.cast(), cap) };
    match o.get_mut(..s.len() + 1) {
        Some(d) => {
            if let Some((nul, body)) = d.split_last_mut() {
                body.copy_from_slice(s);
                *nul = 0;
            }
            c_int::try_from(s.len()).unwrap_or(-1)
        }
        None => -1,
    }
}

/// A contact as C fills it in. Strings may be null (empty).
#[repr(C)]
pub struct SbxAwardQso {
    pub call: *const c_char,
    /// UTC, YYYYMMDD and HHMMSS.
    pub date: u32,
    pub time: u32,
    /// Hz; 0 = not known (give `band` then).
    pub freq_hz: u32,
    /// ADIF band name ("20M"); used when `freq_hz` is 0.
    pub band: *const c_char,
    pub mode: *const c_char,
    pub grid: *const c_char,
    pub state: *const c_char,
    pub iota: *const c_char,
    pub pota: *const c_char,
    pub my_pota: *const c_char,
    pub sota: *const c_char,
    pub my_sota: *const c_char,
    pub vucc: *const c_char,
    pub prop: *const c_char,
    /// ShackBox contact number (0 = none).
    pub id: u32,
    /// ADIF DXCC code, 0 = look the call up.
    pub dxcc: u16,
    pub cqz: u8,
    pub ituz: u8,
    /// SBX_QSL_CARD | SBX_QSL_LOTW | SBX_QSL_EQSL.
    pub qsl: u8,
}

/// # Safety
/// `q`'s strings are NUL-terminated or null.
pub(crate) unsafe fn to_qso(q: &SbxAwardQso) -> AwardQso {
    let mut a = AwardQso::new();
    // SAFETY: as promised.
    unsafe {
        let b: &mut Qso = &mut a.base;
        b.call.set_upper(text(q.call));
        b.date = q.date;
        b.time = q.time;
        if q.freq_hz != 0 {
            b.set_freq(q.freq_hz);
        }
        if b.band.is_empty() {
            b.band.set_upper(text(q.band));
        }
        b.mode.set_upper(text(q.mode));
        b.grid.set_upper(text(q.grid));
        a.state.set_upper(text(q.state));
        a.iota.set_upper(text(q.iota));
        a.pota.set_upper(text(q.pota));
        a.my_pota.set_upper(text(q.my_pota));
        a.sota.set_upper(text(q.sota));
        a.my_sota.set_upper(text(q.my_sota));
        a.vucc.set_upper(text(q.vucc));
        a.prop.set_upper(text(q.prop));
    }
    a.base.their_park.set_upper(
        a.pota
            .as_bytes()
            .split(|&c| c == b',')
            .next()
            .unwrap_or(&[]),
    );
    a.base.my_park.set_upper(
        a.my_pota
            .as_bytes()
            .split(|&c| c == b',')
            .next()
            .unwrap_or(&[]),
    );
    a.id = q.id;
    a.dxcc = q.dxcc;
    a.cqz = q.cqz;
    a.ituz = q.ituz;
    a.qsl = q.qsl;
    a
}

/// Bytes of memory `sbx_awards_work_init` needs.
#[no_mangle]
pub extern "C" fn sbx_awards_work_size() -> u32 {
    work::size::<St>()
}

/// Make an empty tracker in `mem` (`len` bytes, any alignment; the
/// caller's until `sbx_awards_work_done`). 0, -1 null, -2 too small.
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; init writes every field in place.
    unsafe { work::place::<St>(mem, len, TAG, |p| init(p)) }
}

/// Mark `work` unused; the caller may then free it (and the table memory).
///
/// # Safety
/// `work` is null or an area given to `sbx_awards_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<St>(work, TAG) }
}

/// Bytes of memory the index of a prefix table text needs; 0 if the text
/// is empty or too big.
///
/// # Safety
/// `text` is null or `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_table_size(text: *const u8, len: u32) -> u32 {
    // SAFETY: as promised.
    index_size(PrefixTable::count(unsafe { bytes(text, len) }))
}

fn index_size((e, k): (usize, usize)) -> u32 {
    let need =
        e * size_of::<Entity>() + align_of::<Key>() + k * size_of::<Key>() + align_of::<Entity>();
    if e == 0 && k == 0 {
        0
    } else {
        u32::try_from(need).unwrap_or(0)
    }
}

/// Load a prefix table (format in docs/LOGSYNC.md). `text` and `mem` must
/// stay untouched until `sbx_awards_table_unload`, another load, or
/// `sbx_awards_work_done`. The number of entities, or: -1 null text or
/// memory, -2 `mem_len` under `sbx_awards_table_size`, -3 a bad line
/// (`*err_line`, may be null, gets its number and `*err_kind` its kind: 1
/// unknown line, 2 bad entity, 3 prefix before any entity, 4 bad prefix,
/// 5 too many, 6 too big). On error no table is loaded.
///
/// # Safety
/// `text` is `len` readable bytes and `mem` `mem_len` writable bytes, both
/// kept as said above; `err_line` and `err_kind` are null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_table_load(
    work: *mut c_void,
    text: *const u8,
    len: u32,
    mem: *mut c_void,
    mem_len: u32,
    err_line: *mut u32,
    err_kind: *mut c_int,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { load_table(work, text, len, mem, mem_len, (err_line, err_kind), None) }
}

/// Which loader: our own format (`None`) or `cty.csv` with or without its
/// whole-call entries.
///
/// # Safety
/// As for `sbx_awards_table_load`.
unsafe fn load_table(
    work: *mut c_void,
    text: *const u8,
    len: u32,
    mem: *mut c_void,
    mem_len: u32,
    (err_line, err_kind): (*mut u32, *mut c_int),
    cty: Option<bool>,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, SBX_AWARDS_BAD_WORK, |s| {
            s.table = None;
            if text.is_null() || mem.is_null() {
                return -1;
            }
            let t: &'static [u8] = core::slice::from_raw_parts(text, len as usize);
            let (e, k) = match cty {
                None => PrefixTable::count(t),
                Some(x) => PrefixTable::count_cty_csv(t, x),
            };
            if index_size((e, k)) > mem_len {
                return -2;
            }
            let base = mem.cast::<u8>();
            let pad_e = (base as usize).wrapping_neg() & (align_of::<Entity>() - 1);
            let ep = base.add(pad_e).cast::<Entity>();
            for i in 0..e {
                ep.add(i).write(Entity::default());
            }
            let after = base.add(pad_e + e * size_of::<Entity>());
            let pad_k = (after as usize).wrapping_neg() & (align_of::<Key>() - 1);
            let kp = after.add(pad_k).cast::<Key>();
            for i in 0..k {
                kp.add(i).write(Key::default());
            }
            let ents: &'static mut [Entity] = core::slice::from_raw_parts_mut(ep, e);
            let keys: &'static mut [Key] = core::slice::from_raw_parts_mut(kp, k);
            let loaded = match cty {
                None => PrefixTable::load(t, ents, keys),
                Some(x) => PrefixTable::load_cty_csv(t, ents, keys, x),
            };
            match loaded {
                Ok(tb) => {
                    let n = tb.entities();
                    s.table = Some(tb);
                    c_int::try_from(n).unwrap_or(c_int::MAX)
                }
                Err(er) => {
                    if !err_line.is_null() {
                        err_line.write(er.line);
                    }
                    if !err_kind.is_null() {
                        err_kind.write(match er.kind {
                            TableErrorKind::UnknownLine => 1,
                            TableErrorKind::BadEntity => 2,
                            TableErrorKind::NoEntity => 3,
                            TableErrorKind::BadKey => 4,
                            TableErrorKind::TooMany => 5,
                            TableErrorKind::TooBig => 6,
                        });
                    }
                    -3
                }
            }
        })
    }
}

/// Bytes of memory the index of a Country Files `cty.csv` needs (with its
/// whole-call entries when `exact_calls` is non-zero); 0 if empty or too
/// big.
///
/// # Safety
/// `text` is null or `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_cty_size(text: *const u8, len: u32, exact_calls: c_int) -> u32 {
    // SAFETY: as promised.
    index_size(PrefixTable::count_cty_csv(
        unsafe { bytes(text, len) },
        exact_calls != 0,
    ))
}

/// Load a Country Files `cty.csv` (AD1C, MIT licence; the operator's card
/// file) as the prefix table. Returns and errors as
/// `sbx_awards_table_load` (kinds: 1 a line that is not an entity line, 2
/// bad code, continent or zone, 4 bad prefix, 5 too many, 6 too big).
///
/// # Safety
/// As for `sbx_awards_table_load`.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_cty_load(
    work: *mut c_void,
    text: *const u8,
    len: u32,
    exact_calls: c_int,
    mem: *mut c_void,
    mem_len: u32,
    err_line: *mut u32,
    err_kind: *mut c_int,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        load_table(
            work,
            text,
            len,
            mem,
            mem_len,
            (err_line, err_kind),
            Some(exact_calls != 0),
        )
    }
}

/// Forget the table (its memory and text are the caller's again).
///
/// # Safety
/// As for `sbx_awards_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_table_unload(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { on(work, (), |s| s.table = None) }
}

/// What a call resolves to.
#[repr(C)]
pub struct SbxAwardEntity {
    pub dxcc: u16,
    /// Index of the entity in the table (for `sbx_awards_entity_name`).
    pub entity: u16,
    pub cq: u8,
    pub itu: u8,
    /// Continent, NUL-terminated ("NA").
    pub cont: [c_char; 3],
}

/// Look a call up in the loaded table. 0 (and `*out` filled), -1 not a
/// call, -2 maritime or aeronautical mobile, -3 no prefix matches, -4 no
/// table loaded.
///
/// # Safety
/// `call` is NUL-terminated or null; `out` is null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_lookup(
    work: *mut c_void,
    call: *const c_char,
    out: *mut SbxAwardEntity,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, SBX_AWARDS_BAD_WORK, |s| {
            let Some(t) = s.table.as_ref() else { return -4 };
            match t.lookup(text(call)) {
                Ok(r) => {
                    if !out.is_null() {
                        out.write(SbxAwardEntity {
                            dxcc: r.dxcc,
                            entity: r.entity,
                            cq: r.cq,
                            itu: r.itu,
                            cont: [r.cont[0] as c_char, r.cont[1] as c_char, 0],
                        });
                    }
                    0
                }
                Err(LookupError::Invalid(_)) => -1,
                Err(LookupError::Maritime) => -2,
                Err(LookupError::NotFound) => -3,
            }
        })
    }
}

/// The name of table entity `entity` into `out`: its length, or -1.
///
/// # Safety
/// `out` is null or `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_entity_name(
    work: *mut c_void,
    entity: u32,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, SBX_AWARDS_BAD_WORK, |s| match s.table.as_ref() {
            Some(t) if (entity as usize) < t.entities() => {
                put_text(t.name(entity as usize), out, cap)
            }
            _ => -1,
        })
    }
}

/// Count one contact: the SBX_NEW_* bits of what it newly worked, or
/// SBX_NOT_COUNTED (also for a bad `work` or a null `q`).
///
/// # Safety
/// `q` is null or a filled-in contact.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_add(work: *mut c_void, q: *const SbxAwardQso) -> u32 {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, awards::tracker::NOT_COUNTED, |s| match q.as_ref() {
            Some(q) => s.aw.add(&to_qso(q), s.table.as_ref()),
            None => awards::tracker::NOT_COUNTED,
        })
    }
}

/// Count every record of ADIF text (a log file, or a piece of one that
/// holds whole records). Records read.
///
/// # Safety
/// `text` is null or `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_add_adif(work: *mut c_void, text: *const u8, len: u32) -> u32 {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, 0, |s| {
            let mut r = adif::Reader::new(bytes(text, len));
            let mut n = 0u32;
            while let Some(q) = r.next_record() {
                s.aw.add(&q, s.table.as_ref());
                n = n.saturating_add(1);
            }
            n
        })
    }
}

/// Forget every contact (settings and the table stay).
///
/// # Safety
/// As for `sbx_awards_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_clear(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { on(work, (), |s| s.aw.clear()) }
}

/// Which confirmations award `award` (SBX_AWARD_*) accepts, from the next
/// contact added. 0, or -1 for an unknown award.
///
/// # Safety
/// As for `sbx_awards_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_set_accept(work: *mut c_void, award: u32, mask: u32) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, SBX_AWARDS_BAD_WORK, |s| {
            match Award::from_u32(award) {
                Some(a) => {
                    s.aw.set_accept(a, (mask & 0x7f) as u8);
                    0
                }
                None => -1,
            }
        })
    }
}

fn slot(n: u32) -> Option<Slot> {
    Slot::from_index(n as usize)
}

/// The slot number of an ADIF band name ("20M", "SAT"): 4 + band, or -1.
///
/// # Safety
/// `name` is NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_band_slot(name: *const c_char) -> c_int {
    // SAFETY: as the caller promises.
    match band::index(unsafe { text(name) }) {
        Some(b) => c_int::try_from(4 + b).unwrap_or(-1),
        None => -1,
    }
}

/// Number of slots (0 mixed, 1 CW, 2 phone, 3 data, then the bands).
#[no_mangle]
pub extern "C" fn sbx_awards_slots() -> u32 {
    SLOTS as u32
}

/// Worked (`confirmed` 0) or confirmed count of an award in a slot.
///
/// # Safety
/// As for `sbx_awards_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_count(
    work: *mut c_void,
    award: u32,
    slot_n: u32,
    confirmed: c_int,
) -> u32 {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, 0, |s| match (Award::from_u32(award), slot(slot_n)) {
            (Some(a), Some(sl)) => s.aw.count(a, sl, confirmed != 0),
            _ => 0,
        })
    }
}

/// The count for the basic award in a slot (VUCC by band), 0 if none.
#[no_mangle]
pub extern "C" fn sbx_awards_goal(award: u32, slot_n: u32) -> u32 {
    match (Award::from_u32(award), slot(slot_n)) {
        (Some(Award::Vucc), Some(Slot::Band(b))) => band::vucc_goal(b),
        (Some(a), Some(_)) => a.goal(),
        _ => 0,
    }
}

/// The `n`th thing still needed (not worked, or not confirmed) for DXCC
/// (the entity's name; needs a table), WAS (state code) or WAZ (zone
/// number), as text in `out`. Its length, or -1 past the end or for
/// another award.
///
/// # Safety
/// `out` is null or `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_needed(
    work: *mut c_void,
    award: u32,
    slot_n: u32,
    confirmed: c_int,
    n: u32,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, SBX_AWARDS_BAD_WORK, |s| {
            let Some(sl) = slot(slot_n) else { return -1 };
            let c = confirmed != 0;
            match Award::from_u32(award) {
                Some(Award::Dxcc) => {
                    let Some(t) = s.table.as_ref() else { return -1 };
                    match s.aw.dxcc_needed(t, sl, c, n as usize) {
                        Some(i) => put_text(t.name(i), out, cap),
                        None => -1,
                    }
                }
                Some(Award::Was) => match s.aw.was_needed(sl, c).nth(n as usize) {
                    Some(code) => put_text(code.as_bytes(), out, cap),
                    None => -1,
                },
                Some(Award::Waz) => match s.aw.waz_needed(sl, c).nth(n as usize) {
                    Some(z) => {
                        let d = [b'0' + z / 10, b'0' + z % 10];
                        put_text(if z < 10 { &d[1..] } else { &d[..] }, out, cap)
                    }
                    None => -1,
                },
                _ => -1,
            }
        })
    }
}

/// A decode, spot or heard station to check. Strings may be null.
#[repr(C)]
pub struct SbxAwardCand {
    pub call: *const c_char,
    /// Slot number of the band (`sbx_awards_band_slot`), or -1.
    pub band_slot: c_int,
    /// 1 CW, 2 phone, 3 data, 0 not known.
    pub mode_group: c_int,
    pub grid: *const c_char,
    pub park: *const c_char,
    pub summit: *const c_char,
    pub state: *const c_char,
    pub iota: *const c_char,
}

/// The SBX_NEW_* bits a candidate would add (never worked before),
/// without counting it.
///
/// # Safety
/// `c` is null or filled in with NUL-terminated or null strings.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_new_one(work: *mut c_void, c: *const SbxAwardCand) -> u32 {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, 0, |s| {
            let Some(c) = c.as_ref() else { return 0 };
            let cand = Candidate {
                call: text(c.call),
                dxcc: 0,
                band: usize::try_from(c.band_slot)
                    .ok()
                    .and_then(|b| b.checked_sub(4)),
                mode: match c.mode_group {
                    1 => Some(ModeGroup::Cw),
                    2 => Some(ModeGroup::Phone),
                    3 => Some(ModeGroup::Data),
                    _ => None,
                },
                grid: text(c.grid),
                park: text(c.park),
                summit: text(c.summit),
                state: text(c.state),
                iota: text(c.iota),
            };
            s.aw.new_one(&cand, s.table.as_ref())
        })
    }
}

/// Contacts so far toward an activation of `reference` on `date` (POTA,
/// or SOTA when `sota` is non-zero).
///
/// # Safety
/// `reference` is NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_progress(
    work: *mut c_void,
    sota: c_int,
    reference: *const c_char,
    date: u32,
) -> u32 {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, 0, |s| {
            s.aw.activation_progress(sota != 0, text(reference), date)
        })
    }
}

/// Items that did not fit (counts are then low), and contacts counted and
/// skipped (`counted`, `skipped` may be null).
///
/// # Safety
/// The pointers are null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_totals(
    work: *mut c_void,
    counted: *mut u32,
    skipped: *mut u32,
) -> u32 {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, 0, |s| {
            let (a, b) = s.aw.totals();
            if !counted.is_null() {
                counted.write(a);
            }
            if !skipped.is_null() {
                skipped.write(b);
            }
            s.aw.overflow()
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const TABLE: &[u8] = b"E 291 NA 5 8 United States\nP K W N\nE 1 NA 5 9 Canada\nP VE VA\n";

    #[test]
    fn a_table_and_a_contact_through_the_c_functions() {
        let n = sbx_awards_work_size() as usize;
        let mut mem = vec![0xA5u8; n + 3];
        let w = mem[3..].as_mut_ptr().cast::<c_void>();
        assert_eq!(unsafe { sbx_awards_work_init(w, n as u32) }, 0);
        let tn = unsafe { sbx_awards_table_size(TABLE.as_ptr(), TABLE.len() as u32) } as usize;
        let mut tm = vec![0u8; tn + 1];
        // One byte short is refused.
        let r = unsafe {
            sbx_awards_table_load(
                w,
                TABLE.as_ptr(),
                TABLE.len() as u32,
                tm[1..].as_mut_ptr().cast(),
                tn as u32 - 1,
                core::ptr::null_mut(),
                core::ptr::null_mut(),
            )
        };
        assert_eq!(r, -2);
        let r = unsafe {
            sbx_awards_table_load(
                w,
                TABLE.as_ptr(),
                TABLE.len() as u32,
                tm[1..].as_mut_ptr().cast(),
                tn as u32,
                core::ptr::null_mut(),
                core::ptr::null_mut(),
            )
        };
        assert_eq!(r, 2);
        let mut e = SbxAwardEntity {
            dxcc: 0,
            entity: 0,
            cq: 0,
            itu: 0,
            cont: [0; 3],
        };
        assert_eq!(
            unsafe { sbx_awards_lookup(w, c"VE3/K1ABC/P".as_ptr(), &mut e) },
            0
        );
        assert_eq!((e.dxcc, e.cq, e.itu), (1, 5, 9));
        let q = SbxAwardQso {
            call: c"K1ABC".as_ptr(),
            date: 20261201,
            time: 120000,
            freq_hz: 50_313_000,
            band: core::ptr::null(),
            mode: c"FT8".as_ptr(),
            grid: c"FN42".as_ptr(),
            state: c"MA".as_ptr(),
            iota: core::ptr::null(),
            pota: c"K-0001".as_ptr(),
            my_pota: core::ptr::null(),
            sota: core::ptr::null(),
            my_sota: core::ptr::null(),
            vucc: core::ptr::null(),
            prop: core::ptr::null(),
            id: 1,
            dxcc: 0,
            cqz: 0,
            ituz: 0,
            qsl: 2,
        };
        let f = unsafe { sbx_awards_add(w, &q) };
        assert_ne!(f & awards::tracker::NEW_DXCC, 0);
        assert_eq!(unsafe { sbx_awards_count(w, 0, 0, 1) }, 1);
        assert_eq!(unsafe { sbx_awards_count(w, 1, 0, 0) }, 1);
        let six = unsafe { sbx_awards_band_slot(c"6m".as_ptr()) };
        assert_eq!(unsafe { sbx_awards_count(w, 3, six as u32, 0) }, 1);
        assert_eq!(sbx_awards_goal(3, six as u32), 100);
        let mut buf = [0 as c_char; 32];
        assert_eq!(
            unsafe { sbx_awards_needed(w, 0, 0, 0, 0, buf.as_mut_ptr(), 32) },
            6
        );
        assert_eq!(
            unsafe { CStr::from_ptr(buf.as_ptr()) }.to_bytes(),
            b"Canada"
        );
        assert_eq!(
            unsafe { sbx_awards_needed(w, 0, 0, 0, 1, buf.as_mut_ptr(), 32) },
            -1
        );
        unsafe { sbx_awards_work_done(w) };
        assert_eq!(unsafe { sbx_awards_count(w, 0, 0, 0) }, 0);
        assert_eq!(
            unsafe { sbx_awards_lookup(w, c"K1ABC".as_ptr(), &mut e) },
            SBX_AWARDS_BAD_WORK
        );
    }
}

/// 1 a current DXCC entity, 2 a deleted one, 0 not in the ADIF list.
#[no_mangle]
pub extern "C" fn sbx_awards_dxcc_status(code: u32) -> c_int {
    let Ok(c) = u16::try_from(code) else { return 0 };
    if entities::is_current(c) {
        1
    } else if entities::is_deleted(c) {
        2
    } else {
        0
    }
}

/// The ADIF name of DXCC entity `code` (shipped list, no table needed).
/// Its length, or -1 (unknown code, or `out` too small).
///
/// # Safety
/// `out` is null or `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_dxcc_name(code: u32, out: *mut c_char, cap: u32) -> c_int {
    let name = u16::try_from(code).map_or(&[][..], entities::name);
    if name.is_empty() {
        return -1;
    }
    // SAFETY: as the caller promises.
    unsafe { put_text(name, out, cap) }
}

/// DXCC entities in a slot as the award counts them: current entities
/// (`deleted` 0) or deleted ones (`deleted` non-zero), worked or confirmed.
///
/// # Safety
/// As for `sbx_awards_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_dxcc_count(
    work: *mut c_void,
    slot_n: u32,
    confirmed: c_int,
    deleted: c_int,
) -> u32 {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, 0, |s| match slot(slot_n) {
            Some(sl) if deleted != 0 => s.aw.dxcc_deleted(sl, confirmed != 0),
            Some(sl) => s.aw.dxcc_current(sl, confirmed != 0),
            None => 0,
        })
    }
}

/// The code of the `n`th current DXCC entity still needed in a slot (not
/// worked, or not confirmed), from the shipped list; 0 past the end.
///
/// # Safety
/// As for `sbx_awards_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_dxcc_needed(
    work: *mut c_void,
    slot_n: u32,
    confirmed: c_int,
    n: u32,
) -> u32 {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, 0, |s| {
            slot(slot_n)
                .and_then(|sl| s.aw.dxcc_needed_current(sl, confirmed != 0).nth(n as usize))
                .map_or(0, |e| u32::from(e.code))
        })
    }
}

/// The SBX_NEW_DXCC* bits for an entity the caller already knows (a spot
/// that names it): `band_slot` 4 + band or -1, `mode_group` 1 CW, 2 phone,
/// 3 data or 0.
///
/// # Safety
/// As for `sbx_awards_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_awards_new_dxcc(
    work: *mut c_void,
    code: u32,
    band_slot: c_int,
    mode_group: c_int,
) -> u32 {
    let Ok(dxcc) = u16::try_from(code) else {
        return 0;
    };
    let cand = Candidate {
        dxcc,
        band: usize::try_from(band_slot)
            .ok()
            .and_then(|b| b.checked_sub(4)),
        mode: match mode_group {
            1 => Some(ModeGroup::Cw),
            2 => Some(ModeGroup::Phone),
            3 => Some(ModeGroup::Data),
            _ => None,
        },
        ..Candidate::default()
    };
    // SAFETY: as the caller promises.
    unsafe { on(work, 0, |s| s.aw.new_one(&cand, None)) }
}
