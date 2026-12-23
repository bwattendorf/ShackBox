//! C interface for contest logging and ARRL Field Day (see
//! `include/shackbox_contest.h`).
//!
//! One contest log in RAM (500 contacts, about 60 kB on the ARM), the
//! Field Day settings and bonus claims, and Cabrillo text written into the
//! caller's buffer. Contacts from other stations of a group arrive through
//! `sbx_contest_merge_add` and are folded in by `sbx_contest_merge_done`.
//! Integers and pointers only; one task.
//!
//! The same log can live in memory the caller gives instead of the static
//! (see `work`): `sbx_contest_work_size`, `sbx_contest_work_init`, then the
//! `*_in` functions (each the function of the same name, on that log), then
//! `sbx_contest_work_done`. A program that uses only those links none of
//! the static state.

use contest::cabrillo::{self, Header};
use contest::fieldday::{self, Bonus, Class, Source};
use contest::{
    seconds, ContestLog, Entry, Kind, MergeReport, Outcome, Points, Reject, Rules, Scope,
};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, c_void, CStr};
use core::mem::MaybeUninit;

use crate::work;

const CAPACITY: usize = 500;
const BATCH: usize = 32;

struct Fd {
    class: Class,
    transmitters: u8,
    max_mw: u32,
    source: Source,
    bonus: [Option<Bonus>; 19],
}

struct St {
    log: ContestLog<CAPACITY>,
    batch: [Entry; BATCH],
    batched: usize,
    report: MergeReport,
    fd: Fd,
}

/// Make the starting state in place (it is far too big for a task's stack):
/// the Field Day rules, an empty log, class 1B at 5 W, natural power.
///
/// # Safety
/// `p` points at memory for a `St`.
unsafe fn init(p: *mut St) {
    // SAFETY: every field written through the caller's pointer.
    unsafe {
        let log = core::ptr::addr_of_mut!((*p).log).cast::<MaybeUninit<ContestLog<CAPACITY>>>();
        ContestLog::init_in(&mut *log, fieldday::rules());
        let batch = core::ptr::addr_of_mut!((*p).batch).cast::<Entry>();
        for i in 0..BATCH {
            batch.add(i).write(Entry::default());
        }
        core::ptr::addr_of_mut!((*p).batched).write(0);
        core::ptr::addr_of_mut!((*p).report).write(MergeReport::default());
        core::ptr::addr_of_mut!((*p).fd).write(Fd {
            class: Class::B,
            transmitters: 1,
            max_mw: 5_000,
            source: Source::Natural,
            bonus: [None; 19],
        });
    }
}

struct Global(UnsafeCell<MaybeUninit<St>>, UnsafeCell<bool>);
// One task only.
unsafe impl Sync for Global {}

// Built on first use, so the static is all zero (no 60 kB in .data).
static G: Global = Global(
    UnsafeCell::new(MaybeUninit::uninit()),
    UnsafeCell::new(false),
);

fn st() -> &'static mut St {
    // SAFETY: single task, no re-entry.
    unsafe {
        if !*G.1.get() {
            init((*G.0.get()).as_mut_ptr());
            *G.1.get() = true;
        }
        (*G.0.get()).assume_init_mut()
    }
}

// ------------------------------------------------- in caller memory

/// What every `*_in` function returning an int gives for a `work` not made
/// by `sbx_contest_work_init` (or after `sbx_contest_work_done`); those
/// returning an unsigned give 0, and those returning nothing do nothing.
pub const SBX_CONTEST_BAD_WORK: c_int = -9;

const TAG: u32 = 0x434f_4e31; // "CON1"

/// # Safety
/// `w` is null or an area given to `sbx_contest_work_init`; one task.
unsafe fn work_of<'a>(w: *mut c_void) -> Option<&'a mut St> {
    // SAFETY: as the caller promises.
    unsafe { work::get::<St>(w, TAG) }
}

/// Bytes of memory `sbx_contest_work_init` needs (about 62 kB on the ARM).
#[no_mangle]
pub extern "C" fn sbx_contest_work_size() -> u32 {
    work::size::<St>()
}

/// Make a log in `mem` (`len` bytes, any alignment; the caller's until
/// `sbx_contest_work_done`), as the static one starts: Field Day rules,
/// empty, class 1B at 5 W, natural power, no bonus claims. 0, -1 `mem` is
/// null, -2 `len` is under `sbx_contest_work_size()` (nothing written).
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; init writes every field in place.
    unsafe { work::place::<St>(mem, len, TAG, |p| init(p)) }
}

/// Mark `work` unused (later calls with it are refused); the caller may then
/// free it. The log in it is gone: write the Cabrillo or ADIF first.
///
/// # Safety
/// `work` is null or an area given to `sbx_contest_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<St>(work, TAG) }
}

/// Run `f` on `work`'s log, or give `bad`.
///
/// # Safety
/// `work` is null or an area given to `sbx_contest_work_init`.
unsafe fn on<R>(work: *mut c_void, bad: R, f: impl FnOnce(&mut St) -> R) -> R {
    // SAFETY: as the caller promises.
    match unsafe { work_of(work) } {
        Some(s) => f(s),
        None => bad,
    }
}

unsafe fn text<'a>(p: *const c_char) -> &'a str {
    if p.is_null() {
        ""
    } else {
        unsafe { CStr::from_ptr(p) }.to_str().unwrap_or("")
    }
}

fn reject(r: Reject) -> c_int {
    match r {
        Reject::BadCall => -1,
        Reject::BadDate => -2,
        Reject::BadTime => -3,
        Reject::NoMode => -4,
        Reject::Full => -5,
    }
}

fn flags(o: Outcome) -> c_int {
    c_int::from(o.dupe)
        | c_int::from(o.bad_exchange) << 1
        | c_int::from(o.new_mult) << 2
        | c_int::from(o.points) << 8
}

fn scope(s: c_int) -> Option<Scope> {
    match s {
        0 => Some(Scope::Once),
        1 => Some(Scope::PerBand),
        2 => Some(Scope::PerBandMode),
        _ => None,
    }
}

fn kind(k: u8) -> Option<Kind> {
    Some(match k {
        0 => Kind::Rst,
        1 => Kind::Serial,
        2 => Kind::Class,
        3 => Kind::Section,
        4 => Kind::State,
        5 => Kind::Zone,
        6 => Kind::Grid,
        7 => Kind::Name,
        8 => Kind::Power,
        9 => Kind::Any,
        _ => return None,
    })
}

/// Start a Field Day log: the ARRL Field Day rules, the log emptied, the
/// bonus claims and the merge batch kept.
#[no_mangle]
pub extern "C" fn sbx_contest_field_day() {
    field_day(st())
}

fn field_day(s: &mut St) {
    s.log.reset(fieldday::rules());
}

/// Rules for `sbx_contest_define`.
#[repr(C)]
pub struct SbxContestRules {
    /// The Cabrillo CONTEST name.
    pub name: *const c_char,
    /// The fields of the received exchange (0 RST, 1 serial, 2 FD class,
    /// 3 section, 4 state, 5 zone, 6 grid, 7 name, 8 power, 9 any).
    pub kinds: [u8; 6],
    /// How many of `kinds` are used, at most 6.
    pub fields: u8,
    /// 0 = once, 1 = per band, 2 = per band and kind of mode.
    pub dupe_scope: u8,
    pub points_cw: u8,
    pub points_phone: u8,
    pub points_data: u8,
    /// The multiplier field's index, or -1 for none.
    pub mult_field: i8,
    /// Scope of the multiplier, as `dupe_scope`.
    pub mult_scope: u8,
}

/// Start a log with other rules (the log is emptied). 1 if accepted, 0 if
/// not (the log is then untouched).
///
/// # Safety
/// `r` readable, its name NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_define(r: *const SbxContestRules) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { define(st(), r) }
}

/// # Safety
/// As `sbx_contest_define`.
unsafe fn define(s: &mut St, r: *const SbxContestRules) -> c_int {
    // SAFETY: as the caller promises.
    let Some(r) = (unsafe { r.as_ref() }) else {
        return 0;
    };
    let n = usize::from(r.fields);
    if n > contest::MAX_FIELDS {
        return 0;
    }
    let mut ex = [Kind::Any; contest::MAX_FIELDS];
    for (d, &k) in ex.iter_mut().zip(&r.kinds[..n]) {
        match kind(k) {
            Some(k) => *d = k,
            None => return 0,
        }
    }
    let Some(dupe) = scope(c_int::from(r.dupe_scope)) else {
        return 0;
    };
    let mult = if r.mult_field < 0 {
        None
    } else {
        match scope(c_int::from(r.mult_scope)) {
            Some(sc) => Some((r.mult_field.unsigned_abs(), sc)),
            None => return 0,
        }
    };
    let points = Points {
        cw: r.points_cw,
        phone: r.points_phone,
        data: r.points_data,
    };
    // SAFETY: name is NUL-terminated or null.
    let name = unsafe { text(r.name) };
    match Rules::new(name, &ex[..n], dupe, points, mult) {
        Some(rules) => {
            s.log.reset(rules);
            1
        }
        None => 0,
    }
}

/// Empty the log (rules kept).
#[no_mangle]
pub extern "C" fn sbx_contest_clear() {
    st().log.clear();
}

/// Contacts in the log, dupes included.
#[no_mangle]
pub extern "C" fn sbx_contest_count() -> u32 {
    count(st())
}

fn count(s: &mut St) -> u32 {
    s.log.len() as u32
}

/// A contact for `sbx_contest_add` and `sbx_contest_merge_add`.
#[repr(C)]
pub struct SbxContestQso {
    pub call: *const c_char,
    /// UTC, YYYYMMDD and HHMMSS.
    pub date: u32,
    pub time: u32,
    pub freq_hz: u32,
    /// As logged: "CW", "SSB", "FM", "FT8", "RTTY" ...
    pub mode: *const c_char,
    /// The exchanges, fields separated by spaces ("1B CT").
    pub sent: *const c_char,
    pub rcvd: *const c_char,
    /// Which station of the group logged it (0 here).
    pub station: u8,
    /// Cabrillo transmitter number.
    pub tx: u8,
}

/// # Safety
/// `q` readable, its strings NUL-terminated or null.
unsafe fn entry(q: *const SbxContestQso) -> Option<Entry> {
    // SAFETY: as the callers promise.
    let q = unsafe { q.as_ref() }?;
    // SAFETY: as the callers promise.
    let mut e = unsafe {
        Entry::new(text(q.call), q.date, q.time, q.freq_hz, text(q.mode))
            .exchange(text(q.sent), text(q.rcvd))
    };
    e.station = q.station;
    e.tx = q.tx;
    Some(e)
}

/// Log a contact made here (its `station` is ignored: 0). Below 0: refused
/// (-1 call, -2 date, -3 time, -4 no mode, -5 full, -7 null). Otherwise
/// bits: 1 dupe, 2 bad exchange, 4 new multiplier, and the points it scores
/// times 256.
///
/// # Safety
/// `q` readable, its strings NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_add(q: *const SbxContestQso) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { add(st(), q) }
}

/// # Safety
/// As `sbx_contest_add`.
unsafe fn add(s: &mut St, q: *const SbxContestQso) -> c_int {
    // SAFETY: as the caller promises.
    let Some(e) = (unsafe { entry(q) }) else {
        return -7;
    };
    match s.log.add(e.station(0)) {
        Ok(o) => flags(o),
        Err(r) => reject(r),
    }
}

/// While the call is being typed: bit 1 if it would be a dupe, bit 4 if
/// `rcvd` (may be null) would bring a new multiplier.
///
/// # Safety
/// Each pointer NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_check(
    call: *const c_char,
    freq_hz: u32,
    mode: *const c_char,
    rcvd: *const c_char,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { check(st(), call, freq_hz, mode, rcvd) }
}

/// # Safety
/// As `sbx_contest_check`.
unsafe fn check(
    s: &mut St,
    call: *const c_char,
    freq_hz: u32,
    mode: *const c_char,
    rcvd: *const c_char,
) -> c_int {
    // SAFETY: as the caller promises.
    let e = unsafe {
        Entry::new(text(call), 20000101, 0, freq_hz, text(mode)).exchange("", text(rcvd))
    };
    c_int::from(s.log.is_dupe(&e)) | c_int::from(s.log.is_new_mult(&e)) << 2
}

/// Remove contact `i` (a wrong entry). 1 if removed.
#[no_mangle]
pub extern "C" fn sbx_contest_remove(i: u32) -> c_int {
    remove(st(), i)
}

fn remove(s: &mut St, i: u32) -> c_int {
    c_int::from(s.log.remove(i as usize))
}

/// What contact `i` scored, as `sbx_contest_add` reports it; -6 if none.
#[no_mangle]
pub extern "C" fn sbx_contest_outcome(i: u32) -> c_int {
    outcome(st(), i)
}

fn outcome(s: &mut St, i: u32) -> c_int {
    s.log.get(i as usize).map_or(-6, |(_, o)| flags(*o))
}

/// A contact logged by another station of the group (its `station`
/// 1..255). Kept in a batch of 32 and folded in when the batch fills or at
/// `sbx_contest_merge_done`. 0 if taken; below 0 not a record (codes as
/// `sbx_contest_add`).
///
/// # Safety
/// `q` readable, its strings NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_merge_add(q: *const SbxContestQso) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { merge_add(st(), q) }
}

/// # Safety
/// As `sbx_contest_merge_add`.
unsafe fn merge_add(s: &mut St, q: *const SbxContestQso) -> c_int {
    // SAFETY: as the caller promises.
    let Some(e) = (unsafe { entry(q) }) else {
        return -7;
    };
    if let Err(r) = e.validate() {
        s.report.refused += 1;
        return reject(r);
    }
    if s.batched == BATCH {
        flush(s);
    }
    s.batch[s.batched] = e;
    s.batched += 1;
    0
}

fn flush(s: &mut St) {
    let r = s.log.merge(&s.batch[..s.batched]);
    s.batched = 0;
    s.report.added += r.added;
    s.report.repeated += r.repeated;
    s.report.refused += r.refused;
}

/// Fold in the contacts given since the last call. Writes how many were
/// added, were exact repeats (dropped) and were refused (any may be null);
/// returns the number added.
///
/// # Safety
/// Each out pointer writable or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_merge_done(
    added: *mut u32,
    repeated: *mut u32,
    refused: *mut u32,
) -> u32 {
    // SAFETY: as the caller promises.
    unsafe { merge_done(st(), added, repeated, refused) }
}

/// # Safety
/// As `sbx_contest_merge_done`.
unsafe fn merge_done(s: &mut St, added: *mut u32, repeated: *mut u32, refused: *mut u32) -> u32 {
    flush(s);
    let r = core::mem::take(&mut s.report);
    for (p, v) in [
        (added, r.added),
        (repeated, r.repeated),
        (refused, r.refused),
    ] {
        if !p.is_null() {
            // SAFETY: the caller promises a writable u32.
            unsafe { *p = v };
        }
    }
    r.added
}

/// Points from contacts (before multipliers).
#[no_mangle]
pub extern "C" fn sbx_contest_points() -> u32 {
    points(st())
}

fn points(s: &mut St) -> u32 {
    s.log.qso_points()
}

/// Multipliers worked.
#[no_mangle]
pub extern "C" fn sbx_contest_mults() -> u32 {
    mults(st())
}

fn mults(s: &mut St) -> u32 {
    s.log.mults()
}

/// The score: points times multipliers (points alone without a
/// multiplier). For Field Day use `sbx_fd_score`.
#[no_mangle]
pub extern "C" fn sbx_contest_score() -> u32 {
    score(st())
}

fn score(s: &mut St) -> u32 {
    s.log.score()
}

/// Contacts an hour at the pace of the last `n` (10 and 60 are usual),
/// measured up to `date`/`time` (UTC, YYYYMMDD and HHMMSS).
#[no_mangle]
pub extern "C" fn sbx_contest_rate(n: u32, date: u32, time: u32) -> u32 {
    rate(st(), n, date, time)
}

fn rate(s: &mut St, n: u32, date: u32, time: u32) -> u32 {
    s.log.rate(n as usize, seconds(date, time))
}

/// Field Day settings: transmitters 1..99, class letter 'A'..'F', the
/// highest output power in milliwatts, `natural` 1 for power from neither
/// mains nor a generator. 1 if accepted.
#[no_mangle]
pub extern "C" fn sbx_fd_set(
    transmitters: c_int,
    class_letter: c_int,
    max_mw: u32,
    natural: c_int,
) -> c_int {
    fd_set(st(), transmitters, class_letter, max_mw, natural)
}

fn fd_set(
    s: &mut St,
    transmitters: c_int,
    class_letter: c_int,
    max_mw: u32,
    natural: c_int,
) -> c_int {
    let (Ok(t), Some(c)) = (
        u8::try_from(transmitters),
        u8::try_from(class_letter).ok().and_then(Class::from_letter),
    ) else {
        return 0;
    };
    if !(1..=99).contains(&t) {
        return 0;
    }
    let fd = &mut s.fd;
    fd.transmitters = t;
    fd.class = c;
    fd.max_mw = max_mw;
    fd.source = if natural != 0 {
        Source::Natural
    } else {
        Source::Commercial
    };
    1
}

/// The power multiplier (1, 2 or 5) for the Field Day settings.
#[no_mangle]
pub extern "C" fn sbx_fd_power_mult() -> u32 {
    fd_power_mult(st())
}

fn fd_power_mult(s: &mut St) -> u32 {
    fieldday::power_multiplier(s.fd.max_mw, s.fd.source)
}

/// The class as sent ("3A") into `out`, NUL-terminated; its length, or 0
/// if `out` is too small.
///
/// # Safety
/// `out` points to `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fd_class_text(out: *mut c_char, cap: u32) -> u32 {
    // SAFETY: as the caller promises.
    unsafe { fd_class_text(st(), out, cap) }
}

/// # Safety
/// As `sbx_fd_class_text`.
unsafe fn fd_class_text(s: &mut St, out: *mut c_char, cap: u32) -> u32 {
    if out.is_null() || cap == 0 {
        return 0;
    }
    // SAFETY: the caller promises cap bytes.
    let o = unsafe { core::slice::from_raw_parts_mut(out.cast::<u8>(), cap as usize) };
    let fd = &s.fd;
    match fieldday::class_text(fd.transmitters, fd.class, &mut o[..cap as usize - 1]) {
        Some(n) => {
            o[n] = 0;
            n as u32
        }
        None => 0,
    }
}

/// Claim a bonus (0 emergency power, 1 media, 2 public location, 3
/// information table, 4 message to the SM, 5 messages handled, 6
/// satellite, 7 alternate power, 8 W1AW bulletin, 9 educational, 10
/// elected official, 11 agency visit, 12 GOTA contacts, 13 GOTA coach, 14
/// web submission, 15 youth, 16 social media, 17 safety officer, 18 site
/// responsibilities). `count`: transmitters, messages, contacts or youth
/// where the bonus counts them. A new claim of a kind replaces the old.
/// Returns the points it is worth to the class set (0 if the class cannot
/// claim it), -1 for an unknown kind.
#[no_mangle]
pub extern "C" fn sbx_fd_bonus(kind: c_int, count: u32) -> c_int {
    fd_bonus(st(), kind, count)
}

fn fd_bonus(s: &mut St, kind: c_int, count: u32) -> c_int {
    let Some(b) = u8::try_from(kind)
        .ok()
        .and_then(|k| Bonus::from_kind(k, u16::try_from(count).unwrap_or(u16::MAX)))
    else {
        return -1;
    };
    let fd = &mut s.fd;
    if let Some(slot) = usize::try_from(kind).ok().and_then(|k| fd.bonus.get_mut(k)) {
        *slot = Some(b);
    }
    c_int::try_from(b.points(fd.class)).unwrap_or(c_int::MAX)
}

/// Forget every bonus claim.
#[no_mangle]
pub extern "C" fn sbx_fd_bonus_clear() {
    st().fd.bonus = [None; 19];
}

fn bonus_total(fd: &Fd) -> u32 {
    let mut claims = [Bonus::Media; 19];
    let mut n = 0;
    for b in fd.bonus.iter().flatten() {
        claims[n] = *b;
        n += 1;
    }
    fieldday::bonus_points(fd.class, &claims[..n])
}

/// Bonus points claimed (caps and classes applied).
#[no_mangle]
pub extern "C" fn sbx_fd_bonus_total() -> u32 {
    bonus_total(&st().fd)
}

/// The Field Day score: contact points times the power multiplier, plus
/// the bonus points.
#[no_mangle]
pub extern "C" fn sbx_fd_score() -> u32 {
    fd_score(st())
}

fn fd_score(s: &mut St) -> u32 {
    fieldday::score(
        s.log.qso_points(),
        fieldday::power_multiplier(s.fd.max_mw, s.fd.source),
        bonus_total(&s.fd),
    )
}

/// The Cabrillo header, as C strings (null or "" leaves a tag out).
#[repr(C)]
pub struct SbxCabrilloHeader {
    pub contest: *const c_char,
    pub callsign: *const c_char,
    pub location: *const c_char,
    pub category_operator: *const c_char,
    pub category_band: *const c_char,
    pub category_mode: *const c_char,
    pub category_power: *const c_char,
    pub category_station: *const c_char,
    pub category_transmitter: *const c_char,
    pub club: *const c_char,
    pub name: *const c_char,
    pub operators: *const c_char,
    pub created_by: *const c_char,
    pub soapbox: *const c_char,
    /// Below 0: no CLAIMED-SCORE line.
    pub claimed_score: i32,
}

/// Write `n` bytes from a writer into the caller's buffer with a NUL.
unsafe fn out_buf<'a>(out: *mut c_char, cap: u32) -> Option<&'a mut [u8]> {
    if out.is_null() || cap == 0 {
        return None;
    }
    // SAFETY: the caller promises cap bytes.
    Some(unsafe { core::slice::from_raw_parts_mut(out.cast::<u8>(), cap as usize) })
}

fn finish(o: &mut [u8], n: Option<usize>) -> u32 {
    match n {
        Some(n) => {
            o[n] = 0;
            n as u32
        }
        None => {
            o[0] = 0;
            0
        }
    }
}

/// `START-OF-LOG: 3.0` and the header into `out` (NUL-terminated, CR LF
/// lines). Returns the length, or 0 if it does not fit.
///
/// # Safety
/// `h` readable, its strings NUL-terminated or null; `out` has `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_cabrillo_header(
    h: *const SbxCabrilloHeader,
    out: *mut c_char,
    cap: u32,
) -> u32 {
    // SAFETY: as the caller promises.
    let (Some(h), Some(o)) = (unsafe { h.as_ref() }, unsafe { out_buf(out, cap) }) else {
        return 0;
    };
    // SAFETY: each string NUL-terminated or null.
    let hd = unsafe {
        Header {
            contest: text(h.contest),
            callsign: text(h.callsign),
            location: text(h.location),
            category_operator: text(h.category_operator),
            category_band: text(h.category_band),
            category_mode: text(h.category_mode),
            category_power: text(h.category_power),
            category_station: text(h.category_station),
            category_transmitter: text(h.category_transmitter),
            claimed_score: u32::try_from(h.claimed_score).ok(),
            club: text(h.club),
            name: text(h.name),
            operators: text(h.operators),
            created_by: text(h.created_by),
            soapbox: text(h.soapbox),
        }
    };
    let last = o.len() - 1;
    let n = cabrillo::write_header(&hd, &mut o[..last]);
    finish(o, n)
}

/// The `QSO:` line of contact `i` (with `with_tx`, the transmitter number
/// at the end). Returns the length, or 0 if there is no such contact or it
/// does not fit.
///
/// # Safety
/// `mycall` NUL-terminated or null; `out` has `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_cabrillo_qso(
    i: u32,
    mycall: *const c_char,
    with_tx: c_int,
    out: *mut c_char,
    cap: u32,
) -> u32 {
    // SAFETY: as the caller promises.
    unsafe { cabrillo_qso(st(), i, mycall, with_tx, out, cap) }
}

/// # Safety
/// As `sbx_contest_cabrillo_qso`.
unsafe fn cabrillo_qso(
    s: &mut St,
    i: u32,
    mycall: *const c_char,
    with_tx: c_int,
    out: *mut c_char,
    cap: u32,
) -> u32 {
    // SAFETY: as the caller promises.
    let Some(o) = (unsafe { out_buf(out, cap) }) else {
        return 0;
    };
    let Some((e, _)) = s.log.get(i as usize) else {
        o[0] = 0;
        return 0;
    };
    let last = o.len() - 1;
    // SAFETY: mycall NUL-terminated or null.
    let n = cabrillo::write_qso(e, unsafe { text(mycall) }, with_tx != 0, &mut o[..last]);
    finish(o, n)
}

/// `END-OF-LOG:` into `out`. Returns the length, or 0 if it does not fit.
///
/// # Safety
/// `out` has `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_cabrillo_end(out: *mut c_char, cap: u32) -> u32 {
    // SAFETY: as the caller promises.
    let Some(o) = (unsafe { out_buf(out, cap) }) else {
        return 0;
    };
    let last = o.len() - 1;
    let n = cabrillo::write_end(&mut o[..last]);
    finish(o, n)
}

// ------------------------------------- the same, on a log in caller memory
//
// Each `*_in` is the function of the same name on the log in `work` (see
// `sbx_contest_work_init`). For a bad `work`: `SBX_CONTEST_BAD_WORK` where
// the function returns an int, 0 where it returns an unsigned, nothing done
// where it returns nothing.
//
// # Safety (every one)
// `work` is null or an area given to `sbx_contest_work_init`; the other
// pointers as for the function of the same name.

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_field_day_in(work: *mut c_void) {
    unsafe { on(work, (), field_day) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_define_in(
    work: *mut c_void,
    r: *const SbxContestRules,
) -> c_int {
    unsafe { on(work, SBX_CONTEST_BAD_WORK, |s| define(s, r)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_clear_in(work: *mut c_void) {
    unsafe { on(work, (), |s| s.log.clear()) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_count_in(work: *mut c_void) -> u32 {
    unsafe { on(work, 0, count) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_add_in(work: *mut c_void, q: *const SbxContestQso) -> c_int {
    unsafe { on(work, SBX_CONTEST_BAD_WORK, |s| add(s, q)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_check_in(
    work: *mut c_void,
    call: *const c_char,
    freq_hz: u32,
    mode: *const c_char,
    rcvd: *const c_char,
) -> c_int {
    unsafe {
        on(work, SBX_CONTEST_BAD_WORK, |s| {
            check(s, call, freq_hz, mode, rcvd)
        })
    }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_remove_in(work: *mut c_void, i: u32) -> c_int {
    unsafe { on(work, SBX_CONTEST_BAD_WORK, |s| remove(s, i)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_outcome_in(work: *mut c_void, i: u32) -> c_int {
    unsafe { on(work, SBX_CONTEST_BAD_WORK, |s| outcome(s, i)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_merge_add_in(
    work: *mut c_void,
    q: *const SbxContestQso,
) -> c_int {
    unsafe { on(work, SBX_CONTEST_BAD_WORK, |s| merge_add(s, q)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_merge_done_in(
    work: *mut c_void,
    added: *mut u32,
    repeated: *mut u32,
    refused: *mut u32,
) -> u32 {
    unsafe { on(work, 0, |s| merge_done(s, added, repeated, refused)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_points_in(work: *mut c_void) -> u32 {
    unsafe { on(work, 0, points) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_mults_in(work: *mut c_void) -> u32 {
    unsafe { on(work, 0, mults) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_score_in(work: *mut c_void) -> u32 {
    unsafe { on(work, 0, score) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_rate_in(
    work: *mut c_void,
    n: u32,
    date: u32,
    time: u32,
) -> u32 {
    unsafe { on(work, 0, |s| rate(s, n, date, time)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fd_set_in(
    work: *mut c_void,
    transmitters: c_int,
    class_letter: c_int,
    max_mw: u32,
    natural: c_int,
) -> c_int {
    unsafe {
        on(work, SBX_CONTEST_BAD_WORK, |s| {
            fd_set(s, transmitters, class_letter, max_mw, natural)
        })
    }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fd_power_mult_in(work: *mut c_void) -> u32 {
    unsafe { on(work, 0, fd_power_mult) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fd_class_text_in(
    work: *mut c_void,
    out: *mut c_char,
    cap: u32,
) -> u32 {
    unsafe { on(work, 0, |s| fd_class_text(s, out, cap)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fd_bonus_in(work: *mut c_void, kind: c_int, count: u32) -> c_int {
    unsafe { on(work, SBX_CONTEST_BAD_WORK, |s| fd_bonus(s, kind, count)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fd_bonus_clear_in(work: *mut c_void) {
    unsafe { on(work, (), |s| s.fd.bonus = [None; 19]) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fd_bonus_total_in(work: *mut c_void) -> u32 {
    unsafe { on(work, 0, |s| bonus_total(&s.fd)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fd_score_in(work: *mut c_void) -> u32 {
    unsafe { on(work, 0, fd_score) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_contest_cabrillo_qso_in(
    work: *mut c_void,
    i: u32,
    mycall: *const c_char,
    with_tx: c_int,
    out: *mut c_char,
    cap: u32,
) -> u32 {
    unsafe { on(work, 0, |s| cabrillo_qso(s, i, mycall, with_tx, out, cap)) }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn c(s: &[u8]) -> *const c_char {
        s.as_ptr().cast()
    }

    // One test, as the interface has one global log.
    #[test]
    fn field_day_and_a_generic_contest_through_the_c_interface() {
        sbx_contest_field_day();
        assert_eq!(sbx_fd_set(1, c_int::from(b'B'), 5_000, 1), 1);
        assert_eq!(sbx_fd_set(0, c_int::from(b'B'), 5_000, 1), 0);
        assert_eq!(sbx_fd_set(1, c_int::from(b'G'), 5_000, 1), 0);
        assert_eq!(sbx_fd_power_mult(), 5);
        let qso = |call: &[u8],
                   date: u32,
                   time: u32,
                   khz: u32,
                   mode: &[u8],
                   sent: &[u8],
                   rcvd: &[u8],
                   station: u8| SbxContestQso {
            call: c(call),
            date,
            time,
            freq_hz: khz * 1000,
            mode: c(mode),
            sent: c(sent),
            rcvd: c(rcvd),
            station,
            tx: 1,
        };
        let add = |call: &[u8], time: u32, khz: u32, mode: &[u8], rcvd: &[u8]| -> c_int {
            // SAFETY: NUL-terminated literals.
            unsafe { sbx_contest_add(&qso(call, 20260627, time, khz, mode, b"1B CT\0", rcvd, 0)) }
        };
        assert_eq!(add(b"K1ABC\0", 180100, 14025, b"CW\0", b"3A CT\0"), 2 << 8);
        // SAFETY: NUL-terminated literals.
        assert_eq!(
            unsafe { sbx_contest_check(c(b"K1ABC\0"), 14_030_000, c(b"CW\0"), core::ptr::null()) },
            1
        );
        assert_eq!(
            add(b"K1ABC\0", 180300, 14030, b"CW\0", b"3A CT\0"),
            1,
            "dupe, 0 points"
        );
        assert_eq!(add(b"K1ABC\0", 181000, 14250, b"SSB\0", b"3A CT\0"), 1 << 8);
        assert_eq!(
            add(b"K4BAD\0", 183500, 14035, b"CW\0", b"3G GA\0"),
            2,
            "bad exchange"
        );
        assert_eq!(add(b"XX\0", 183500, 14035, b"CW\0", b"3A GA\0"), -1);
        assert_eq!(sbx_contest_count(), 4);
        assert_eq!(sbx_contest_outcome(1), 1);
        assert_eq!(sbx_contest_outcome(9), -6);
        // Another station's contacts: one new, one dupe of ours, one repeat.
        let m = |call: &[u8], time: u32, khz: u32| -> c_int {
            // SAFETY: NUL-terminated literals.
            unsafe {
                sbx_contest_merge_add(&qso(
                    call, 20260627, time, khz, b"FT8\0", b"1B CT\0", b"2A NH\0", 2,
                ))
            }
        };
        // SAFETY: null is refused.
        assert_eq!(unsafe { sbx_contest_add(core::ptr::null()) }, -7);
        assert_eq!(m(b"W2XYZ\0", 181500, 14074), 0);
        assert_eq!(m(b"W2XYZ\0", 181500, 14074), 0);
        assert_eq!(m(b"W2XYZ\0", 182000, 14080), 0);
        assert_eq!(m(b"Q\0", 182000, 14080), -1);
        let (mut a, mut r, mut f) = (0, 0, 0);
        // SAFETY: valid out pointers.
        assert_eq!(unsafe { sbx_contest_merge_done(&mut a, &mut r, &mut f) }, 2);
        assert_eq!((a, r, f), (2, 1, 1));
        // CW 2 + SSB 1 + FT8 2.
        assert_eq!(sbx_contest_points(), 5);
        assert_eq!(sbx_contest_count(), 6);
        // Bonuses for class B.
        assert_eq!(sbx_fd_bonus(0, 1), 100);
        assert_eq!(sbx_fd_bonus(17, 0), 0, "safety officer: class A only");
        assert_eq!(sbx_fd_bonus(15, 3), 40);
        assert_eq!(sbx_fd_bonus(19, 1), -1);
        assert_eq!(sbx_fd_bonus_total(), 140);
        assert_eq!(sbx_fd_score(), 5 * 5 + 140);
        let mut buf = [0 as c_char; 256];
        // SAFETY: 256 bytes.
        let n = unsafe { sbx_fd_class_text(buf.as_mut_ptr(), 256) };
        // SAFETY: NUL-terminated by the call.
        assert_eq!(
            (n, unsafe { CStr::from_ptr(buf.as_ptr()) }.to_bytes()),
            (2, &b"1B"[..])
        );
        // Cabrillo.
        let h = SbxCabrilloHeader {
            contest: c(b"ARRL-FD\0"),
            callsign: c(b"W1BAW\0"),
            location: c(b"CT\0"),
            category_operator: core::ptr::null(),
            category_band: core::ptr::null(),
            category_mode: core::ptr::null(),
            category_power: c(b"QRP\0"),
            category_station: core::ptr::null(),
            category_transmitter: core::ptr::null(),
            club: core::ptr::null(),
            name: core::ptr::null(),
            operators: core::ptr::null(),
            created_by: core::ptr::null(),
            soapbox: core::ptr::null(),
            claimed_score: i32::try_from(sbx_fd_score()).unwrap_or(-1),
        };
        // SAFETY: valid header and buffer.
        let n = unsafe { sbx_contest_cabrillo_header(&h, buf.as_mut_ptr(), 256) };
        // SAFETY: NUL-terminated by the call.
        let t = unsafe { CStr::from_ptr(buf.as_ptr()) }.to_bytes();
        assert_eq!(t.len(), n as usize);
        assert!(t.starts_with(b"START-OF-LOG: 3.0\r\nCONTEST: ARRL-FD\r\nCALLSIGN: W1BAW\r\nLOCATION: CT\r\nCATEGORY-POWER: QRP\r\nCLAIMED-SCORE: 165\r\n"));
        // SAFETY: too small a buffer is refused.
        assert_eq!(
            unsafe { sbx_contest_cabrillo_header(&h, buf.as_mut_ptr(), 20) },
            0
        );
        // SAFETY: valid buffer.
        let n = unsafe { sbx_contest_cabrillo_qso(0, c(b"W1BAW\0"), 0, buf.as_mut_ptr(), 256) };
        // SAFETY: NUL-terminated by the call.
        assert_eq!(
            unsafe { CStr::from_ptr(buf.as_ptr()) }.to_bytes(),
            b"QSO: 14025 CW 2026-06-27 1801 W1BAW         1B CT K1ABC         3A CT\r\n"
        );
        assert!(n > 0);
        // SAFETY: valid buffer.
        assert_eq!(
            unsafe { sbx_contest_cabrillo_qso(99, c(b"W1BAW\0"), 0, buf.as_mut_ptr(), 256) },
            0
        );
        // SAFETY: valid buffer.
        assert_eq!(
            unsafe { sbx_contest_cabrillo_end(buf.as_mut_ptr(), 256) },
            13
        );
        assert_eq!(sbx_contest_remove(0), 1);
        // The dupe K1ABC CW now counts: CW 2 + SSB 1 + FT8 2 still.
        assert_eq!(sbx_contest_points(), 5);

        // A made-up contest: RST and state, state multiplier per band.
        let rules = SbxContestRules {
            name: c(b"TEST-QP\0"),
            kinds: [0, 4, 0, 0, 0, 0],
            fields: 2,
            dupe_scope: 1,
            points_cw: 3,
            points_phone: 1,
            points_data: 2,
            mult_field: 1,
            mult_scope: 1,
        };
        // SAFETY: valid rules.
        assert_eq!(unsafe { sbx_contest_define(&rules) }, 1);
        assert_eq!(sbx_contest_count(), 0);
        // An unknown kind, an out-of-range multiplier field, a bad scope, too
        // many fields, null: refused, and the log keeps its rules.
        for bad in [
            SbxContestRules {
                kinds: [10, 4, 0, 0, 0, 0],
                ..rules
            },
            SbxContestRules {
                mult_field: 2,
                ..rules
            },
            SbxContestRules {
                dupe_scope: 3,
                ..rules
            },
            SbxContestRules { fields: 7, ..rules },
        ] {
            // SAFETY: valid pointer.
            assert_eq!(unsafe { sbx_contest_define(&bad) }, 0);
        }
        // SAFETY: null is refused.
        assert_eq!(unsafe { sbx_contest_define(core::ptr::null()) }, 0);
        let qp = |call: &[u8], time: u32, khz: u32, rcvd: &[u8]| -> c_int {
            // SAFETY: NUL-terminated literals.
            unsafe {
                sbx_contest_add(&qso(
                    call,
                    20260912,
                    time,
                    khz,
                    b"CW\0",
                    b"599 CT\0",
                    rcvd,
                    0,
                ))
            }
        };
        assert_eq!(qp(b"W1AA\0", 140000, 14030, b"599 MA\0"), 4 | 3 << 8);
        // SAFETY: NUL-terminated literals.
        assert_eq!(
            unsafe { sbx_contest_check(c(b"W1AB\0"), 14_030_000, c(b"CW\0"), c(b"599 NH\0")) },
            4
        );
        assert_eq!(qp(b"W1AB\0", 140100, 14031, b"599 MA\0"), 3 << 8);
        assert_eq!(qp(b"W1AC\0", 140200, 7030, b"599 MA\0"), 4 | 3 << 8);
        assert_eq!(
            (
                sbx_contest_points(),
                sbx_contest_mults(),
                sbx_contest_score()
            ),
            (9, 2, 18)
        );
        // Three contacts from 14:00 to 14:02, asked at 14:03: 3 in 180 s.
        assert_eq!(sbx_contest_rate(10, 20260912, 140300), 60);
        sbx_contest_clear();
        assert_eq!(sbx_contest_count(), 0);
    }

    /// The log in caller memory (never the static: the test above owns that):
    /// too small or not made is refused, two areas are two logs, and a
    /// Field Day runs as through the static functions.
    #[test]
    fn a_log_in_caller_memory() {
        let size = sbx_contest_work_size();
        let mut mem = vec![0u8; 2 * size as usize + 8];
        let (lo, hi) = mem.split_at_mut(size as usize + 5);
        let (a, b) = (
            lo[5..].as_mut_ptr().cast::<c_void>(),
            hi.as_mut_ptr().cast::<c_void>(),
        );
        let qso = |call: &[u8], time: u32, khz: u32, mode: &[u8], rcvd: &[u8], station: u8| {
            SbxContestQso {
                call: c(call),
                date: 20260627,
                time,
                freq_hz: khz * 1000,
                mode: c(mode),
                sent: c(b"1B CT\0"),
                rcvd: c(rcvd),
                station,
                tx: 1,
            }
        };
        let mut buf = [0 as c_char; 256];
        // SAFETY (all below): the test's own memory, buffers and literals.
        unsafe {
            assert_eq!(
                sbx_contest_work_init(core::ptr::null_mut(), size),
                work::WORK_NULL
            );
            assert_eq!(
                sbx_contest_work_init(a, size - 1),
                work::WORK_SMALL,
                "one byte short"
            );
            // Not made: refused, nothing done.
            let k1 = qso(b"K1ABC\0", 180100, 14025, b"CW\0", b"3A CT\0", 0);
            assert_eq!(sbx_contest_add_in(a, &k1), SBX_CONTEST_BAD_WORK);
            assert_eq!(sbx_contest_count_in(a), 0);
            assert_eq!(
                sbx_fd_set_in(a, 1, c_int::from(b'B'), 5_000, 1),
                SBX_CONTEST_BAD_WORK
            );
            assert_eq!(sbx_fd_score_in(a), 0);
            sbx_contest_clear_in(a);

            assert_eq!(sbx_contest_work_init(a, size), 0);
            assert_eq!(sbx_contest_work_init(b, size), 0);
            // As the static log starts: Field Day, 1B, 5 W natural.
            assert_eq!(sbx_fd_power_mult_in(a), 5);
            assert_eq!(sbx_fd_class_text_in(a, buf.as_mut_ptr(), 256), 2);
            assert_eq!(CStr::from_ptr(buf.as_ptr()).to_bytes(), b"1B");
            assert_eq!(sbx_contest_add_in(a, &k1), 2 << 8);
            assert_eq!(
                sbx_contest_check_in(a, c(b"K1ABC\0"), 14_030_000, c(b"CW\0"), core::ptr::null()),
                1
            );
            assert_eq!(
                sbx_contest_check_in(b, c(b"K1ABC\0"), 14_030_000, c(b"CW\0"), core::ptr::null()),
                0,
                "b is another log"
            );
            assert_eq!(
                sbx_contest_add_in(a, &qso(b"K1ABC\0", 180300, 14030, b"CW\0", b"3A CT\0", 0)),
                1,
                "dupe"
            );
            assert_eq!(
                sbx_contest_add_in(a, &qso(b"K1ABC\0", 181000, 14250, b"SSB\0", b"3A CT\0", 0)),
                1 << 8
            );
            assert_eq!(sbx_contest_outcome_in(a, 2), 1 << 8);
            assert_eq!(sbx_contest_outcome_in(a, 9), -6);
            assert_eq!(
                sbx_contest_merge_add_in(
                    a,
                    &qso(b"W2XYZ\0", 181500, 14074, b"FT8\0", b"2A NH\0", 2)
                ),
                0
            );
            assert_eq!(
                sbx_contest_merge_add_in(
                    a,
                    &qso(b"W2XYZ\0", 181500, 14074, b"FT8\0", b"2A NH\0", 2)
                ),
                0
            );
            let (mut ad, mut rp, mut rf) = (0, 0, 0);
            assert_eq!(sbx_contest_merge_done_in(a, &mut ad, &mut rp, &mut rf), 1);
            assert_eq!((ad, rp, rf), (1, 1, 0));
            assert_eq!((sbx_contest_count_in(a), sbx_contest_count_in(b)), (4, 0));
            assert_eq!(sbx_contest_points_in(a), 5);
            assert_eq!(sbx_contest_mults_in(a), 0);
            assert_eq!(sbx_contest_score_in(a), 5);
            assert_eq!(sbx_contest_rate_in(b, 2, 20260627, 182000), 0);
            assert_eq!(sbx_fd_bonus_in(a, 0, 1), 100);
            assert_eq!(sbx_fd_bonus_in(a, 19, 1), -1);
            assert_eq!(sbx_fd_bonus_total_in(a), 100);
            assert_eq!(sbx_fd_score_in(a), 5 * 5 + 100);
            assert_eq!(sbx_fd_set_in(a, 3, c_int::from(b'A'), 150_000, 0), 1);
            assert_eq!(sbx_fd_power_mult_in(a), 1);
            sbx_fd_bonus_clear_in(a);
            assert_eq!(sbx_fd_bonus_total_in(a), 0);
            let n = sbx_contest_cabrillo_qso_in(a, 0, c(b"W1BAW\0"), 0, buf.as_mut_ptr(), 256);
            assert!(n > 0);
            assert_eq!(
                CStr::from_ptr(buf.as_ptr()).to_bytes(),
                b"QSO: 14025 CW 2026-06-27 1801 W1BAW         1B CT K1ABC         3A CT\r\n"
            );
            assert_eq!(
                sbx_contest_cabrillo_qso_in(b, 0, c(b"W1BAW\0"), 0, buf.as_mut_ptr(), 256),
                0
            );
            assert_eq!(sbx_contest_remove_in(a, 0), 1);
            assert_eq!(sbx_contest_count_in(a), 3);

            // Other rules, then full at the static log's 500.
            let rules = SbxContestRules {
                name: c(b"TEST-QP\0"),
                kinds: [0, 4, 0, 0, 0, 0],
                fields: 2,
                dupe_scope: 1,
                points_cw: 3,
                points_phone: 1,
                points_data: 2,
                mult_field: 1,
                mult_scope: 1,
            };
            assert_eq!(sbx_contest_define_in(a, &rules), 1);
            assert_eq!(
                sbx_contest_define_in(a, &SbxContestRules { fields: 7, ..rules }),
                0
            );
            assert_eq!(sbx_contest_count_in(a), 0);
            let mut last = 0;
            for i in 0..CAPACITY as u32 + 3 {
                let call = format!("K{}AB{}\0", i % 10, (b'A' + (i / 10 % 26) as u8) as char);
                let q = SbxContestQso {
                    call: call.as_ptr().cast(),
                    sent: c(b"599 CT\0"),
                    rcvd: c(b"599 MA\0"),
                    ..qso(b"\0", 120000, 7030, b"CW\0", b"\0", 0)
                };
                last = sbx_contest_add_in(a, &q);
            }
            assert_eq!(last, -5, "full");
            assert_eq!(sbx_contest_count_in(a) as usize, CAPACITY);
            sbx_contest_clear_in(a);
            assert_eq!(sbx_contest_count_in(a), 0);
            sbx_contest_field_day_in(a);
            assert_eq!(sbx_contest_add_in(a, &k1), 2 << 8);

            // Done: refused again; the other area still works.
            sbx_contest_work_done(a);
            assert_eq!(sbx_contest_count_in(a), 0);
            assert_eq!(sbx_contest_add_in(a, &k1), SBX_CONTEST_BAD_WORK);
            assert_eq!(sbx_contest_add_in(b, &k1), 2 << 8);
            sbx_contest_work_done(b);
        }
    }
}
