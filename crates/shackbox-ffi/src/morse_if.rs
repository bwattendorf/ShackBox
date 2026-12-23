//! C interface for the Morse trainer (`include/shackbox_morse.h`,
//! `sbx_morse_*`): settings and snapshots, the practice text generator,
//! training files, the echo trainer, the paddle keyer and keyed-input
//! decoder for the sidetone, copy scoring, the QSO bot, the games, progress
//! and the audiobook reader.
//!
//! **Never transmits.** This file gives text, tone on/off for the speaker
//! sidetone and scores; it has no key line, PTT or transmit request, and
//! does not touch the transmit keyer in `cw_if.rs` (a test below checks
//! both). Integers and pointers only (soft-float caller, hard-float
//! library). Call from one task, never an interrupt.
//!
//! **Memory the caller lends** (`work.rs`): the trainer's whole state (about
//! 9 KB: settings, progress, the games, the training file's index, the
//! copy scorer, the book's chapters) lives in one work area the caller
//! gives with `sbx_morse_work_init` while the trainer is in use (the page
//! open) and takes back after `sbx_morse_work_done`; nothing of it sits in
//! a static. With no area lent every call that needs the state does
//! nothing and gives its "none" value (-1 for most, 0 where 0 means none:
//! no tone, no event, no new best), never touching memory. The calls that
//! need no state (setting limits and names, characters, Koch lessons,
//! sizes, saved-place bytes) work either way.

use core::ffi::{c_char, c_int, c_void, CStr};
use core::sync::atomic::{AtomicPtr, Ordering};
use cw::keyin::{KeyDecoder, KeyOut};
use cw::paddle::{Paddle, PaddleMode};
use morse_trainer::book::{timing, Book, Chapters, Mark, MARK_BYTES};
use morse_trainer::chain::{Chain, ChainResult};
use morse_trainer::chars::{koch_mask, koch_new_char, CHARS};
use morse_trainer::copy::Scorer;
use morse_trainer::echo::{Echo, Verdict};
use morse_trainer::file::{FileError, FileIndex};
use morse_trainer::game::{Event, Falling, GAME_BYTES, MAX_LETTERS};
use morse_trainer::gen::{Ctx, Generator, Kind};
use morse_trainer::pileup::{Answer, Pileup};
use morse_trainer::progress::{best, Progress};
use morse_trainer::qso::{fact, Outcome, QsoBot};
use morse_trainer::settings::{f, Load, SetError, Settings, Snapshots, SPECS};
use morse_trainer::util::Text;

use crate::work;

/// Key ticks a second (`sbx_morse_key_tick` every 1 ms).
const KEY_TPS: u32 = 1000;

/// The work area's contents: everything the trainer keeps between calls.
struct State {
    s: Settings,
    snaps: Snapshots,
    prog: Progress,
    gen: Option<Generator>,
    file_ptr: *const u8,
    file_len: usize,
    file_err_line: u32,
    echo: Option<Echo>,
    paddle: Paddle,
    keyin: Option<KeyDecoder>,
    key_text: Text<64>,
    qso: Option<QsoBot>,
    game: Option<Falling>,
    chain: Option<Chain>,
    pile: Option<Pileup>,
    book: Book,
    /// The lent training file's line index.
    file: FileIndex,
    scorer: Scorer,
    /// The book's chapter starts, as read.
    chapters: Chapters,
}

const TAG: u32 = 0x4d4f_5231; // "MOR1"

/// The lent work area (`sbx_morse_work_init`), or null.
static WORK: AtomicPtr<c_void> = AtomicPtr::new(core::ptr::null_mut());

/// The trainer's state, if a work area is lent. Not inlined: some eighty
/// calls each asking for it inline cost about 3 KB of code on the ARM.
#[inline(never)]
fn st() -> Option<&'static mut State> {
    // SAFETY: WORK is null or the area given to sbx_morse_work_init, the
    // caller's until sbx_morse_work_done (which clears WORK first); one
    // task, no re-entry (module comment), and no call keeps the reference
    // past its return or asks for a second one while it holds one.
    unsafe { work::get::<State>(WORK.load(Ordering::Acquire), TAG) }
}

/// Bytes of RAM the trainer's state takes: the work area's size (lent while
/// in use, not static).
pub const RAM_BYTES: usize = work::size::<State>() as usize;
// Budget: the trainer's work area stays under 24 KB.
const _: () = assert!(RAM_BYTES < 24 * 1024);

/// Bytes `sbx_morse_work_init` needs (about 9 KB; any alignment: the
/// state starts at the first aligned address, which the size allows for).
#[no_mangle]
pub extern "C" fn sbx_morse_work_size() -> u32 {
    work::size::<State>()
}

/// Lend `mem` (`len` bytes, the caller's until `sbx_morse_work_done`) and
/// start the trainer in it: settings at their defaults, progress and
/// snapshots empty, nothing running. 0; -1 `mem` NULL, -2 `len` under
/// `sbx_morse_work_size()`, -3 an area is lent already (done it first);
/// refused, nothing is written and nothing changes.
///
/// # Safety
/// `mem` is NULL or `len` writable bytes nothing else uses until
/// `sbx_morse_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_work_init(mem: *mut c_void, len: u32) -> c_int {
    if st().is_some() {
        return -3;
    }
    // SAFETY: the caller's memory, as promised; each field is written in
    // place (the state is too big for the calling task's stack).
    let r = unsafe {
        work::place::<State>(mem, len, TAG, |p| {
            use core::ptr::addr_of_mut;
            addr_of_mut!((*p).s).write(Settings::new());
            addr_of_mut!((*p).snaps).write(Snapshots::new());
            addr_of_mut!((*p).prog).write(Progress::new());
            addr_of_mut!((*p).gen).write(None);
            addr_of_mut!((*p).file_ptr).write(core::ptr::null());
            addr_of_mut!((*p).file_len).write(0);
            addr_of_mut!((*p).file_err_line).write(0);
            addr_of_mut!((*p).echo).write(None);
            addr_of_mut!((*p).paddle).write(Paddle::new(KEY_TPS));
            addr_of_mut!((*p).keyin).write(None);
            addr_of_mut!((*p).key_text).write(Text::new());
            addr_of_mut!((*p).qso).write(None);
            addr_of_mut!((*p).game).write(None);
            addr_of_mut!((*p).chain).write(None);
            addr_of_mut!((*p).pile).write(None);
            addr_of_mut!((*p).book).write(Book::new());
            addr_of_mut!((*p).file).write(FileIndex::new());
            addr_of_mut!((*p).scorer).write(Scorer::new());
            addr_of_mut!((*p).chapters).write(Chapters::new());
        })
    };
    if r == 0 {
        WORK.store(mem, Ordering::Release);
    }
    r
}

/// Take the work area back: every call after this refuses (as with none
/// lent) until the next `sbx_morse_work_init`; the caller may then free
/// it. The lent training file is let go with it. Nothing lent: nothing.
#[no_mangle]
pub extern "C" fn sbx_morse_work_done() {
    let mem = WORK.swap(core::ptr::null_mut(), Ordering::AcqRel);
    // SAFETY: mem is null or the area given to sbx_morse_work_init, still
    // the caller's (they free it only after this call).
    unsafe { work::done::<State>(mem, TAG) };
}

unsafe fn cstr<'a>(p: *const c_char) -> Option<&'a str> {
    if p.is_null() {
        return None;
    }
    unsafe { CStr::from_ptr(p) }.to_str().ok()
}

/// Copy `s` and a NUL to `out` (room for `cap` bytes). Returns the length,
/// or -1 when it does not fit or `out` is NULL.
unsafe fn put(s: &str, out: *mut c_char, cap: c_int) -> c_int {
    if out.is_null() || cap <= 0 || s.len() >= cap as usize {
        return -1;
    }
    let dst = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    if let Some(d) = dst.get_mut(..s.len()) {
        d.copy_from_slice(s.as_bytes());
    }
    if let Some(z) = dst.get_mut(s.len()) {
        *z = 0;
    }
    s.len() as c_int
}

unsafe fn set_out<T>(p: *mut T, v: T) {
    if !p.is_null() {
        unsafe { *p = v };
    }
}

fn file_data(ptr: *const u8, len: usize) -> &'static [u8] {
    if ptr.is_null() {
        return &[];
    }
    // SAFETY: the caller keeps the lent buffer alive and unchanged until
    // sbx_morse_file_release or the next lend (header).
    unsafe { core::slice::from_raw_parts(ptr, len) }
}

// ---------------------------------------------------------------- settings

/// Every setting back to its default (progress and snapshots are kept).
#[no_mangle]
pub extern "C" fn sbx_morse_defaults() {
    let Some(g) = st() else { return };
    g.s = Settings::new();
}

/// Set setting `id` (`SBX_MORSE_*`). 0, -1 no such setting, -2 out of
/// range, -3 conflicts with another setting.
#[no_mangle]
pub extern "C" fn sbx_morse_set(id: c_int, value: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    let (Ok(id), Ok(v)) = (u8::try_from(id), u16::try_from(value)) else {
        return if (0..SPECS.len() as c_int).contains(&id) {
            -2
        } else {
            -1
        };
    };
    match g.s.set(id, v) {
        Ok(()) => 0,
        Err(SetError::NoSuchSetting) => -1,
        Err(SetError::OutOfRange) | Err(SetError::BadValue) => -2,
        Err(SetError::Conflict) => -3,
    }
}

/// A setting's value, or -1 for no such setting.
#[no_mangle]
pub extern "C" fn sbx_morse_get(id: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    match u8::try_from(id) {
        Ok(i) if (i as usize) < SPECS.len() => g.s.get(i) as c_int,
        _ => -1,
    }
}

/// Number of settings.
#[no_mangle]
pub extern "C" fn sbx_morse_settings_count() -> c_int {
    SPECS.len() as c_int
}

/// A setting's limits: minimum, maximum, step, and whether 0 (off) is also
/// allowed. 0, or -1 for no such setting.
///
/// # Safety
/// Each pointer is NULL or points to an int.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_setting_range(
    id: c_int,
    min: *mut c_int,
    max: *mut c_int,
    step: *mut c_int,
    zero_ok: *mut c_int,
) -> c_int {
    let Some(sp) = usize::try_from(id).ok().and_then(|i| SPECS.get(i)) else {
        return -1;
    };
    unsafe {
        set_out(min, sp.min as c_int);
        set_out(max, sp.max as c_int);
        set_out(step, sp.step as c_int);
        set_out(zero_ok, sp.zero as c_int);
    }
    0
}

/// A setting's name (for the settings page). Length, or -1.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_setting_name(id: c_int, out: *mut c_char, cap: c_int) -> c_int {
    match usize::try_from(id).ok().and_then(|i| SPECS.get(i)) {
        Some(sp) => unsafe { put(sp.name, out, cap) },
        None => -1,
    }
}

/// The practice set (bit i = character i of `sbx_morse_char`). 0, or -1
/// for an empty set or bits past the last character.
#[no_mangle]
pub extern "C" fn sbx_morse_set_practice(mask: u64) -> c_int {
    let Some(g) = st() else { return -1 };
    if g.s.set_practice_set(mask).is_ok() {
        0
    } else {
        -1
    }
}

#[no_mangle]
pub extern "C" fn sbx_morse_get_practice() -> u64 {
    let Some(g) = st() else { return 0 };
    g.s.practice_set()
}

/// Own call sign for the QSO bot (A-Z, 0-9, '/', up to 10; "" clears).
/// 0, or -1.
///
/// # Safety
/// `call` is NUL-terminated or NULL.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_set_call(call: *const c_char) -> c_int {
    let Some(g) = st() else { return -1 };
    match unsafe { cstr(call) } {
        Some(c) if g.s.set_call(c).is_ok() => 0,
        _ => -1,
    }
}

/// Own name for the QSO bot (A-Z and space, up to 10). 0, or -1.
///
/// # Safety
/// `name` is NUL-terminated or NULL.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_set_name(name: *const c_char) -> c_int {
    let Some(g) = st() else { return -1 };
    match unsafe { cstr(name) } {
        Some(n) if g.s.set_name(n).is_ok() => 0,
        _ => -1,
    }
}

/// Bytes `sbx_morse_settings_save` writes.
#[no_mangle]
pub extern "C" fn sbx_morse_settings_bytes() -> c_int {
    Settings::BYTES as c_int
}

/// Write the settings file contents. Bytes written, or -1 (too small).
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_settings_save(out: *mut u8, cap: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    if out.is_null() || cap < Settings::BYTES as c_int {
        return -1;
    }
    let mut b = [0u8; Settings::BYTES];
    g.s.to_bytes(&mut b);
    unsafe { core::ptr::copy_nonoverlapping(b.as_ptr(), out, b.len()) };
    Settings::BYTES as c_int
}

/// Load the settings file. 0 loaded, 1 an older file (new settings at
/// their defaults), 2 damaged or unreadable: every setting at its default.
///
/// # Safety
/// `buf` has `len` bytes (or is NULL).
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_settings_load(buf: *const u8, len: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    let data = if buf.is_null() || len <= 0 {
        &[][..]
    } else {
        unsafe { core::slice::from_raw_parts(buf, len as usize) }
    };
    let (s, how) = Settings::from_bytes(data);
    g.s = s;
    match how {
        Load::Ok => 0,
        Load::Upgraded => 1,
        Load::Defaults => 2,
    }
}

/// Store the settings in snapshot slot 0..7. 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_morse_snap_store(slot: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    let s = g.s;
    match usize::try_from(slot) {
        Ok(i) if g.snaps.store(i, &s) => 0,
        _ => -1,
    }
}

/// Recall snapshot `slot`. 0, or -1 (empty or no such slot).
#[no_mangle]
pub extern "C" fn sbx_morse_snap_recall(slot: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    match usize::try_from(slot).ok().and_then(|i| g.snaps.recall(i)) {
        Some(s) => {
            g.s = s;
            0
        }
        None => -1,
    }
}

/// Delete snapshot `slot`. 0, or -1 (already empty or no such slot).
#[no_mangle]
pub extern "C" fn sbx_morse_snap_delete(slot: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    match usize::try_from(slot) {
        Ok(i) if g.snaps.delete(i) => 0,
        _ => -1,
    }
}

#[no_mangle]
pub extern "C" fn sbx_morse_snaps_bytes() -> c_int {
    Snapshots::BYTES as c_int
}

/// Write the snapshots file contents. Bytes written, or -1.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_snaps_save(out: *mut u8, cap: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    if out.is_null() || cap < Snapshots::BYTES as c_int {
        return -1;
    }
    let mut b = [0u8; Snapshots::BYTES];
    g.snaps.to_bytes(&mut b);
    unsafe { core::ptr::copy_nonoverlapping(b.as_ptr(), out, b.len()) };
    Snapshots::BYTES as c_int
}

/// Load snapshots (damaged: none). Returns the slots in use.
///
/// # Safety
/// `buf` has `len` bytes (or is NULL).
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_snaps_load(buf: *const u8, len: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    let data = if buf.is_null() || len <= 0 {
        &[][..]
    } else {
        unsafe { core::slice::from_raw_parts(buf, len as usize) }
    };
    g.snaps = Snapshots::from_bytes(data);
    (0..Snapshots::SLOTS)
        .filter(|&i| g.snaps.recall(i).is_some())
        .count() as c_int
}

// ------------------------------------------------------- characters, Koch

/// Number of characters (`sbx_morse_char` indices).
#[no_mangle]
pub extern "C" fn sbx_morse_chars() -> c_int {
    CHARS.len() as c_int
}

/// Character `i` as text ("A", "<SK>"). Length, or -1.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_char(i: c_int, out: *mut c_char, cap: c_int) -> c_int {
    match usize::try_from(i).ok().and_then(|i| CHARS.get(i)) {
        Some(c) => unsafe { put(c, out, cap) },
        None => -1,
    }
}

/// Characters learned by Koch lesson `lesson` (a character mask).
#[no_mangle]
pub extern "C" fn sbx_morse_koch_mask(lesson: c_int) -> u64 {
    koch_mask(u16::try_from(lesson).unwrap_or(0))
}

/// The character Koch lesson `lesson` adds. Length, or -1.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_koch_new(lesson: c_int, out: *mut c_char, cap: c_int) -> c_int {
    match u16::try_from(lesson)
        .ok()
        .filter(|&l| l >= 1)
        .and_then(koch_new_char)
    {
        Some(c) => unsafe { put(c, out, cap) },
        None => -1,
    }
}

// ---------------------------------------------------------------- generator

/// Start the generator: `kind` `SBX_MORSE_GEN_*`, `seed` any number (same
/// seed, same text), `koch_only` 1 limits words, calls and abbreviations to
/// the Koch characters learned. 0, or -1 for an unknown kind.
#[no_mangle]
pub extern "C" fn sbx_morse_gen_start(kind: c_int, seed: u32, koch_only: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    let Some(k) = u8::try_from(kind).ok().and_then(Kind::from_u8) else {
        return -1;
    };
    let mut gen = Generator::new(k, seed);
    gen.set_koch_filter(koch_only != 0);
    g.gen = Some(gen);
    0
}

/// The next item. Length; 0 when finished (word limit, or no file); -1
/// for no generator or `cap` too small.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_gen_next(out: *mut c_char, cap: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    let data = file_data(g.file_ptr, g.file_len);
    let ctx = Ctx {
        progress: Some(&g.prog),
        file: (!data.is_empty()).then_some((&g.file, data)),
    };
    let Some(gen) = g.gen.as_mut() else { return -1 };
    match gen.next(&g.s, &ctx) {
        Some(item) => unsafe { put(item.as_str(), out, cap) },
        None => unsafe { put("", out, cap) },
    }
}

/// The last item again (stop/next/repeat). Length, or -1.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_gen_repeat(out: *mut c_char, cap: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    match g.gen.as_ref() {
        Some(g) => unsafe { put(g.last().as_str(), out, cap) },
        None => -1,
    }
}

/// The training-file line the next word comes from (save it to resume),
/// or -1.
#[no_mangle]
pub extern "C" fn sbx_morse_gen_file_line() -> c_int {
    let Some(g) = st() else { return -1 };
    g.gen.as_ref().map_or(-1, |g| g.file_line() as c_int)
}

/// Continue a training file from line `line`. 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_morse_gen_seek_line(line: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    match (g.gen.as_mut(), usize::try_from(line)) {
        (Some(g), Ok(l)) => {
            g.seek_file_line(l);
            0
        }
        _ => -1,
    }
}

// ------------------------------------------------------------ training file

/// Lend a training file's bytes (read from \SHACKBOX\MORSE). The buffer
/// must stay alive and unchanged until `sbx_morse_file_release` or the next
/// lend. Returns the number of items, or (nothing lent) -1 too big, -2 no
/// items, -3 too many lines, -4 a line too long, -5 not plain text, -6 a
/// character with no Morse code, -7 an unknown prosign; the line is in
/// `sbx_morse_file_error_line`.
///
/// # Safety
/// `data` points to `len` bytes that stay valid as above.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_file_lend(data: *const u8, len: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    g.file_ptr = core::ptr::null();
    g.file_len = 0;
    g.file_err_line = 0;
    if data.is_null() || len < 0 {
        return -2;
    }
    let bytes = unsafe { core::slice::from_raw_parts(data, len as usize) };
    match g.file.build(bytes) {
        Ok(n) => {
            g.file_ptr = data;
            g.file_len = len as usize;
            n as c_int
        }
        Err(e) => {
            g.file_err_line = e.line();
            match e {
                FileError::TooBig => -1,
                FileError::Empty => -2,
                FileError::TooManyLines => -3,
                FileError::LineTooLong { .. } => -4,
                FileError::NotText { .. } => -5,
                FileError::Unsendable { .. } => -6,
                FileError::BadProsign { .. } => -7,
            }
        }
    }
}

/// The line of the last refused file's error (1-based; 0 none).
#[no_mangle]
pub extern "C" fn sbx_morse_file_error_line() -> c_int {
    let Some(g) = st() else { return 0 };
    g.file_err_line as c_int
}

/// Stop using the lent file (the caller may free it after this).
#[no_mangle]
pub extern "C" fn sbx_morse_file_release() {
    let Some(g) = st() else { return };
    g.file_ptr = core::ptr::null();
    g.file_len = 0;
    g.file.clear();
}

// -------------------------------------------------------------- echo

/// Start the echo trainer at the speed setting.
#[no_mangle]
pub extern "C" fn sbx_morse_echo_start() {
    let Some(g) = st() else { return };
    g.echo = Some(Echo::new(&g.s));
}

/// Give the echo trainer the item to send. 0, or -1.
///
/// # Safety
/// `item` is NUL-terminated or NULL.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_echo_prompt(item: *const c_char) -> c_int {
    let Some(g) = st() else { return -1 };
    match (g.echo.as_mut(), unsafe { cstr(item) }) {
        (Some(e), Some(t)) => {
            if e.prompt(t) {
                0
            } else {
                -1
            }
        }
        _ => -1,
    }
}

/// The operator's answer: 1 right, 0 wrong (send the item again), 2 wrong
/// and out of tries (go on), -1 nothing was asked.
///
/// # Safety
/// `text` is NUL-terminated or NULL.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_echo_answer(text: *const c_char) -> c_int {
    let Some(g) = st() else { return -1 };
    let t = unsafe { cstr(text) }.unwrap_or("");
    let Some(e) = g.echo.as_mut() else { return -1 };
    match e.answer(&g.s, t, Some(&mut g.prog)) {
        Verdict::Right => 1,
        Verdict::Again { .. } => 0,
        Verdict::Missed => 2,
        Verdict::NoPrompt => -1,
    }
}

/// Speed for the next echo item, WPM (-1 not started).
#[no_mangle]
pub extern "C" fn sbx_morse_echo_wpm() -> c_int {
    let Some(g) = st() else { return -1 };
    g.echo.as_ref().map_or(-1, |e| e.wpm() as c_int)
}

// ------------------------------------------------- paddle and key decoder

/// Set up the paddle keyer and the keyed-input decoder from the settings
/// (keyer mode, speed, weight, latch points, latency, auto character
/// space, paddle reverse), at a 1 ms tick.
#[no_mangle]
pub extern "C" fn sbx_morse_key_start() {
    let Some(g) = st() else { return };
    let s = g.s;
    let mode = PaddleMode::from_u8(s.get(f::KEYER_MODE) as u8).unwrap_or(PaddleMode::IambicB);
    let mut p = Paddle::new(KEY_TPS);
    p.set_mode(mode);
    // Every value below is checked by the settings ranges, so these
    // setters accept them.
    let _ = p.set_speed(s.char_wpm() as u32, s.get(f::WEIGHT) as u32);
    let _ = p.set_latch_pct(
        s.get(f::LATCH_DIT_PCT) as u32,
        s.get(f::LATCH_DAH_PCT) as u32,
    );
    let _ = p.set_latency(s.get(f::LATENCY) as u32);
    let _ = p.set_autochar(s.get(f::AUTOCHAR) as u32);
    p.set_reverse(s.get(f::PADDLE_REVERSE) == 1);
    g.paddle = p;
    // A straight key's speed wanders: the decoder follows it.
    g.keyin = Some(KeyDecoder::new(
        KEY_TPS,
        s.char_wpm() as u32,
        mode == PaddleMode::Straight,
    ));
    g.key_text.clear();
}

/// One 1 ms tick with the paddle (or straight key on `dit`) contacts as
/// they are now. Returns 1 while the sidetone should sound. Speaker only.
#[no_mangle]
pub extern "C" fn sbx_morse_key_tick(dit: c_int, dah: c_int) -> c_int {
    let Some(g) = st() else { return 0 };
    let tone = g.paddle.tick(dit != 0, dah != 0);
    let Some(k) = g.keyin.as_mut() else {
        return tone as c_int;
    };
    k.tick(tone);
    while let Some(o) = k.pop() {
        let s = match o {
            KeyOut::Text(t) => t,
            KeyOut::Unknown => "*",
            KeyOut::Space => " ",
        };
        if !g.key_text.push_str(s) {
            break; // full until read
        }
    }
    tone as c_int
}

/// The operator stopped keying: give out the last character.
#[no_mangle]
pub extern "C" fn sbx_morse_key_flush() {
    let Some(g) = st() else { return };
    let Some(k) = g.keyin.as_mut() else { return };
    k.flush();
    while let Some(o) = k.pop() {
        if let KeyOut::Text(t) = o {
            g.key_text.push_str(t);
        }
    }
}

/// Text keyed since the last read ('*' for a pattern that is no
/// character, ' ' between words). Length (0 none), or -1.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_key_read(out: *mut c_char, cap: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    let n = unsafe { put(g.key_text.as_str(), out, cap) };
    if n >= 0 {
        g.key_text.clear();
    }
    n
}

// ------------------------------------------------------------------ copy

#[repr(C)]
#[derive(Clone, Copy, Default, Debug)]
pub struct SbxMorseCopy {
    pub sent: c_int,
    pub errors: c_int,
    pub cer_permille: c_int,
    pub right: c_int,
    pub best_run: c_int,
}

/// Score a copy (`got`) against what was sent. Counts each character in
/// the progress statistics (when the keep-stats setting is on). 0, or -1.
///
/// # Safety
/// `sent` and `got` are NUL-terminated; `out` points to a struct.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_copy_score(
    sent: *const c_char,
    got: *const c_char,
    out: *mut SbxMorseCopy,
) -> c_int {
    let Some(g) = st() else { return -1 };
    let (Some(a), Some(b)) = (unsafe { cstr(sent) }, unsafe { cstr(got) }) else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    let keep = g.s.get(f::KEEP_STATS) == 1;
    let r = g
        .scorer
        .score(a, b, if keep { Some(&mut g.prog) } else { None });
    g.prog.offer(best::COPY_RUN, r.best_run as u32);
    unsafe {
        *out = SbxMorseCopy {
            sent: r.sent as c_int,
            errors: r.errors as c_int,
            cer_permille: r.cer_permille.min(i32::MAX as u32) as c_int,
            right: r.right as c_int,
            best_run: r.best_run as c_int,
        };
    }
    0
}

// ------------------------------------------------------------------- QSO

/// Start the QSO bot (kind, level and exchange from the settings).
/// `bot_calls` 1: it calls CQ first (read it with `sbx_morse_qso_reply`).
#[no_mangle]
pub extern "C" fn sbx_morse_qso_start(seed: u32, bot_calls: c_int) {
    let Some(g) = st() else { return };
    g.qso = Some(QsoBot::new(&g.s, seed, bot_calls != 0));
}

/// The operator sent `text` (one over). 0, or -1 (no bot).
///
/// # Safety
/// `text` is NUL-terminated or NULL.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_qso_hear(text: *const c_char) -> c_int {
    let Some(g) = st() else { return -1 };
    let t = unsafe { cstr(text) }.unwrap_or("");
    match g.qso.as_mut() {
        Some(b) => {
            b.hear(t, Some(&mut g.prog));
            0
        }
        None => -1,
    }
}

/// What the bot sends now, for the sidetone (0: nothing). Length or -1.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_qso_reply(out: *mut c_char, cap: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    match g.qso.as_ref() {
        Some(b) => unsafe { put(b.reply(), out, cap) },
        None => -1,
    }
}

/// The bot's speed, WPM (-1 no bot).
#[no_mangle]
pub extern "C" fn sbx_morse_qso_wpm() -> c_int {
    let Some(g) = st() else { return -1 };
    g.qso.as_ref().map_or(-1, |b| b.wpm() as c_int)
}

/// 0 going, 1 complete, 2 the bot gave up, -1 no bot.
#[no_mangle]
pub extern "C" fn sbx_morse_qso_state() -> c_int {
    let Some(g) = st() else { return -1 };
    match g.qso.as_ref().map(|b| b.outcome()) {
        Some(Outcome::Going) => 0,
        Some(Outcome::Complete) => 1,
        Some(Outcome::GaveUp) => 2,
        None => -1,
    }
}

/// The bot's call sign. Length or -1.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_qso_call(out: *mut c_char, cap: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    match g.qso.as_ref() {
        Some(b) => unsafe { put(b.call(), out, cap) },
        None => -1,
    }
}

/// Facts in the bot's current over (`SBX_MORSE_FACT_*` bits), -1 no bot.
#[no_mangle]
pub extern "C" fn sbx_morse_qso_facts() -> c_int {
    let Some(g) = st() else { return -1 };
    g.qso.as_ref().map_or(-1, |b| b.facts() as c_int)
}

/// The value the bot last sent for one fact (one `SBX_MORSE_FACT_*` bit):
/// length (0 not sent), or -1 (no bot, not one fact, `cap` too small).
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_qso_fact(which: c_int, out: *mut c_char, cap: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    let Some(b) = g.qso.as_ref() else { return -1 };
    let Ok(w) = u8::try_from(which) else {
        return -1;
    };
    if w == 0 || w & fact::ALL != w || !w.is_power_of_two() {
        return -1;
    }
    unsafe { put(b.fact_text(w), out, cap) }
}

#[repr(C)]
#[derive(Clone, Copy, Default, Debug)]
pub struct SbxMorseQsoCheck {
    /// Facts in the bot's current over and those copied right.
    pub sent: c_int,
    pub right: c_int,
    /// The copy scored against the whole over.
    pub copy: SbxMorseCopy,
}

/// Check the operator's copy of the bot's current over (call it before
/// `sbx_morse_qso_hear` moves on). Counts each character in the progress
/// statistics when the keep-stats setting is on. 0, or -1 (no bot, NULL).
///
/// # Safety
/// `copied` is NUL-terminated; `out` points to a struct.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_qso_check(
    copied: *const c_char,
    out: *mut SbxMorseQsoCheck,
) -> c_int {
    let Some(g) = st() else { return -1 };
    let Some(t) = (unsafe { cstr(copied) }) else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    let Some(b) = g.qso.as_ref() else { return -1 };
    let keep = g.s.get(f::KEEP_STATS) == 1;
    let r = b.check_copy(
        t,
        &mut g.scorer,
        if keep { Some(&mut g.prog) } else { None },
    );
    let c = r.score;
    unsafe {
        *out = SbxMorseQsoCheck {
            sent: r.sent as c_int,
            right: r.right as c_int,
            copy: SbxMorseCopy {
                sent: c.sent as c_int,
                errors: c.errors as c_int,
                cer_permille: c.cer_permille.min(i32::MAX as u32) as c_int,
                right: c.right as c_int,
                best_run: c.best_run as c_int,
            },
        };
    }
    0
}

// ------------------------------------------------------------------ games

fn pool(s: &Settings) -> u64 {
    if s.get(f::KOCH_ORDER) == 1 {
        s.practice_set()
    } else {
        koch_mask(s.get(f::KOCH_LESSON))
    }
}

/// Start falling letters with the Koch characters learned (or the practice
/// set in custom order) at the game speed setting.
#[no_mangle]
pub extern "C" fn sbx_morse_game_start(seed: u32) {
    let Some(g) = st() else { return };
    g.game = Some(Falling::new(seed, pool(&g.s), g.s.get(f::GAME_SPEED)));
}

/// Let `ms` (0..1000) pass.
#[no_mangle]
pub extern "C" fn sbx_morse_game_tick(ms: c_int) {
    let Some(g) = st() else { return };
    if let Some(game) = g.game.as_mut() {
        game.tick(u32::try_from(ms).unwrap_or(0));
    }
}

/// The operator keyed one character. Points scored, or -1 (a miss or no
/// game).
///
/// # Safety
/// `text` is NUL-terminated or NULL.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_game_key(text: *const c_char) -> c_int {
    let Some(g) = st() else { return -1 };
    let t = unsafe { cstr(text) }.unwrap_or("");
    g.game
        .as_mut()
        .and_then(|game| game.key(t))
        .map_or(-1, |p| p.min(i32::MAX as u32) as c_int)
}

/// Letter slot `i` (0..7): its text to `out`, position in thousandths to
/// `x` (across) and `y` (fallen). 1 falling, 0 empty slot, -1 bad slot or
/// no game.
///
/// # Safety
/// `out` has room for `cap` bytes; `x` and `y` are NULL or point to ints.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_game_letter(
    i: c_int,
    out: *mut c_char,
    cap: c_int,
    x: *mut c_int,
    y: *mut c_int,
) -> c_int {
    let Some(g) = st() else { return -1 };
    let Some(game) = g.game.as_ref() else {
        return -1;
    };
    let Some(l) = usize::try_from(i)
        .ok()
        .filter(|&i| i < MAX_LETTERS)
        .and_then(|i| game.letters().get(i))
    else {
        return -1;
    };
    if !l.active {
        return 0;
    }
    unsafe {
        put(l.text(), out, cap);
        set_out(x, l.x as c_int);
        set_out(y, l.y() as c_int);
    }
    1
}

/// The next game event: returns its kind (`SBX_MORSE_EV_*`) with slot or
/// level in `a` and points in `b`; 0 when there is none.
///
/// # Safety
/// `a` and `b` are NULL or point to ints.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_game_event(a: *mut c_int, b: *mut c_int) -> c_int {
    let Some(g) = st() else { return 0 };
    let Some(e) = g.game.as_mut().and_then(|g| g.event()) else {
        return 0;
    };
    let (k, va, vb) = match e {
        Event::Spawn(s) => (1, s as c_int, 0),
        Event::Cleared { slot, points } => (2, slot as c_int, points.min(i32::MAX as u32) as c_int),
        Event::Landed(s) => (3, s as c_int, 0),
        Event::LevelUp(l) => (4, l as c_int, 0),
        Event::GameOver => (5, 0, 0),
        Event::Streak(n) => (6, n as c_int, 0),
    };
    unsafe {
        set_out(a, va);
        set_out(b, vb);
    }
    k
}

/// Score, lives and level; returns 1 when the game is over, 0 while it
/// runs, -1 no game.
///
/// # Safety
/// Each pointer is NULL or points to an int.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_game_status(
    score: *mut c_int,
    lives: *mut c_int,
    level: *mut c_int,
) -> c_int {
    let Some(g) = st() else { return -1 };
    let Some(game) = g.game.as_ref() else {
        return -1;
    };
    unsafe {
        set_out(score, game.score.min(i32::MAX as u32) as c_int);
        set_out(lives, game.lives as c_int);
        set_out(level, game.level as c_int);
    }
    game.over() as c_int
}

/// Bytes of a saved game (`sbx_morse_game_save`).
#[no_mangle]
pub extern "C" fn sbx_morse_game_save_bytes() -> c_int {
    GAME_BYTES as c_int
}

/// Save the game in progress (letters in flight are not kept). Length, or
/// -1 (no game, or `cap` too small).
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_game_save(out: *mut u8, cap: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    let Some(game) = g.game.as_ref() else {
        return -1;
    };
    if out.is_null() || cap < GAME_BYTES as c_int {
        return -1;
    }
    let b = game.save();
    unsafe { core::slice::from_raw_parts_mut(out, GAME_BYTES) }.copy_from_slice(&b);
    GAME_BYTES as c_int
}

/// Resume a saved game (the screen starts clear). 0, or -1 for a damaged,
/// newer or impossible record (the current game, if any, is kept).
///
/// # Safety
/// `buf` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_game_load(buf: *const u8, len: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    if buf.is_null() || len < 0 {
        return -1;
    }
    let data = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    match Falling::load(data) {
        Some(game) => {
            g.game = Some(game);
            0
        }
        None => -1,
    }
}

/// Accuracy in thousandths (hits over hits, wrong keys and landings), with
/// the counters and the current run of clean hits; -1 no game.
///
/// # Safety
/// Each pointer is NULL or points to an int.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_game_accuracy(
    hits: *mut c_int,
    wrong: *mut c_int,
    landed: *mut c_int,
    run: *mut c_int,
) -> c_int {
    let Some(g) = st() else { return -1 };
    let Some(game) = g.game.as_ref() else {
        return -1;
    };
    let c = |v: u32| v.min(i32::MAX as u32) as c_int;
    unsafe {
        set_out(hits, c(game.hits()));
        set_out(wrong, c(game.wrong()));
        set_out(landed, c(game.landed()));
        set_out(run, game.run() as c_int);
    }
    c(game.accuracy_permille())
}

/// Start the memory chain with the learned characters.
#[no_mangle]
pub extern "C" fn sbx_morse_chain_start(seed: u32) {
    let Some(g) = st() else { return };
    g.chain = Some(Chain::new(seed, pool(&g.s)));
}

/// The chain to send. Length or -1.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_chain_prompt(out: *mut c_char, cap: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    match g.chain.as_ref() {
        Some(c) => unsafe { put(c.prompt().as_str(), out, cap) },
        None => -1,
    }
}

/// The operator's answer: 1 right (the chain grew; send it again), 0 the
/// game is over, -1 no game.
///
/// # Safety
/// `text` is NUL-terminated or NULL.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_chain_answer(text: *const c_char) -> c_int {
    let Some(g) = st() else { return -1 };
    let t = unsafe { cstr(text) }.unwrap_or("");
    match g.chain.as_mut().map(|c| c.answer(t)) {
        Some(ChainResult::Grew(_)) => 1,
        Some(ChainResult::Over(_)) => 0,
        None => -1,
    }
}

/// Longest chain repeated (-1 no game).
#[no_mangle]
pub extern "C" fn sbx_morse_chain_score() -> c_int {
    let Some(g) = st() else { return -1 };
    g.chain.as_ref().map_or(-1, |c| c.score as c_int)
}

/// Start a pileup around the speed setting, calls from the region setting.
#[no_mangle]
pub extern "C" fn sbx_morse_pile_start(seed: u32) {
    let Some(g) = st() else { return };
    g.pile = Some(Pileup::new(
        seed,
        g.s.get(f::WPM),
        g.s.get(f::CALL_REGION) as u8,
    ));
}

/// Callers this round (-1 no game).
#[no_mangle]
pub extern "C" fn sbx_morse_pile_count() -> c_int {
    let Some(g) = st() else { return -1 };
    g.pile.as_ref().map_or(-1, |p| p.callers().len() as c_int)
}

/// Caller `i`: call to `out`, pitch offset Hz, WPM, start delay ms, worked
/// 0/1. Length of the call, or -1.
///
/// # Safety
/// `out` has room for `cap` bytes; each other pointer is NULL or an int.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_pile_caller(
    i: c_int,
    out: *mut c_char,
    cap: c_int,
    pitch_offset: *mut c_int,
    wpm: *mut c_int,
    delay_ms: *mut c_int,
    worked: *mut c_int,
) -> c_int {
    let Some(g) = st() else { return -1 };
    let Some(p) = g.pile.as_ref() else { return -1 };
    let Some(c) = usize::try_from(i).ok().and_then(|i| p.callers().get(i)) else {
        return -1;
    };
    unsafe {
        set_out(pitch_offset, c.pitch_offset as c_int);
        set_out(wpm, c.wpm as c_int);
        set_out(delay_ms, c.delay_ms as c_int);
        set_out(worked, c.worked as c_int);
        put(c.call.as_str(), out, cap)
    }
}

/// The operator's answer: 1 worked (caller index to `who`), 2 these
/// callers call again (bit mask to `who`), 0 no match, -1 no game.
///
/// # Safety
/// `text` is NUL-terminated or NULL; `who` is NULL or points to an int.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_pile_answer(text: *const c_char, who: *mut c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    let t = unsafe { cstr(text) }.unwrap_or("");
    let Some(p) = g.pile.as_mut() else { return -1 };
    match p.answer(t) {
        Answer::Worked { caller, .. } => {
            unsafe { set_out(who, caller as c_int) };
            1
        }
        Answer::Again(m) => {
            unsafe { set_out(who, m as c_int) };
            2
        }
        Answer::Nil => 0,
    }
}

/// Pileup score (-1 no game).
#[no_mangle]
pub extern "C" fn sbx_morse_pile_score() -> c_int {
    let Some(g) = st() else { return -1 };
    g.pile
        .as_ref()
        .map_or(-1, |p| p.score.min(i32::MAX as u32) as c_int)
}

// --------------------------------------------------------------- progress

/// Offer the current games' scores to the high scores. Returns a bit mask
/// of new bests (bit `SBX_MORSE_BEST_*`).
#[no_mangle]
pub extern "C" fn sbx_morse_record_scores() -> c_int {
    let Some(g) = st() else { return 0 };
    let mut m = 0;
    if g.game.as_ref().is_some_and(|x| x.record(&mut g.prog)) {
        m |= 1 << best::FALLING;
    }
    if g.chain.as_ref().is_some_and(|x| x.record(&mut g.prog)) {
        m |= 1 << best::CHAIN;
    }
    if g.pile.as_ref().is_some_and(|x| x.record(&mut g.prog)) {
        m |= 1 << best::PILEUP;
    }
    m
}

/// High score `slot` (`SBX_MORSE_BEST_*`), or -1.
#[no_mangle]
pub extern "C" fn sbx_morse_best(slot: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    match usize::try_from(slot) {
        Ok(s) if s < morse_trainer::progress::N_BEST => {
            g.prog.best(s).min(i32::MAX as u32) as c_int
        }
        _ => -1,
    }
}

#[no_mangle]
pub extern "C" fn sbx_morse_reset_scores() {
    let Some(g) = st() else { return };
    g.prog.reset_scores();
}

#[no_mangle]
pub extern "C" fn sbx_morse_reset_stats() {
    let Some(g) = st() else { return };
    g.prog.reset_stats();
}

/// Tries and misses of character `i`. 0, or -1.
///
/// # Safety
/// `tries` and `misses` are NULL or point to ints.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_char_stats(
    i: c_int,
    tries: *mut c_int,
    misses: *mut c_int,
) -> c_int {
    let Some(g) = st() else { return -1 };
    let Some(i) = usize::try_from(i).ok().filter(|&i| i < CHARS.len()) else {
        return -1;
    };
    let (t, m) = g.prog.stats(i);
    unsafe {
        set_out(tries, t as c_int);
        set_out(misses, m as c_int);
    }
    0
}

/// Koch lesson passed (the screen sets it when the operator moves on).
#[no_mangle]
pub extern "C" fn sbx_morse_set_koch_level(level: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    match u8::try_from(level) {
        Ok(l) if l as u16 <= morse_trainer::chars::KOCH_LESSONS => {
            g.prog.koch_level = l;
            0
        }
        _ => -1,
    }
}

#[no_mangle]
pub extern "C" fn sbx_morse_koch_level() -> c_int {
    let Some(g) = st() else { return -1 };
    g.prog.koch_level as c_int
}

/// Add practice minutes.
#[no_mangle]
pub extern "C" fn sbx_morse_add_minutes(min: c_int) {
    let Some(g) = st() else { return };
    let p = &mut g.prog;
    p.minutes = p.minutes.saturating_add(u32::try_from(min).unwrap_or(0));
}

#[no_mangle]
pub extern "C" fn sbx_morse_progress_bytes() -> c_int {
    Progress::BYTES as c_int
}

/// Write the progress file contents. Bytes written, or -1.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_progress_save(out: *mut u8, cap: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    if out.is_null() || cap < Progress::BYTES as c_int {
        return -1;
    }
    let mut b = [0u8; Progress::BYTES];
    g.prog.to_bytes(&mut b);
    unsafe { core::ptr::copy_nonoverlapping(b.as_ptr(), out, b.len()) };
    Progress::BYTES as c_int
}

/// Load progress. 0, or -1 (damaged or not this layout: a fresh start).
///
/// # Safety
/// `buf` has `len` bytes (or is NULL).
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_progress_load(buf: *const u8, len: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    let data = if buf.is_null() || len <= 0 {
        &[][..]
    } else {
        unsafe { core::slice::from_raw_parts(buf, len as usize) }
    };
    match Progress::from_bytes(data) {
        Some(p) => {
            g.prog = p;
            0
        }
        None => {
            g.prog = Progress::new();
            -1
        }
    }
}

// ------------------------------------------------------------------- book

/// Start (or resume) a book at byte `offset`, chapter `chapter`; then push
/// the file from that offset.
#[no_mangle]
pub extern "C" fn sbx_morse_book_start(offset: u64, chapter: c_int) {
    let Some(g) = st() else { return };
    g.book.start_at(offset, u16::try_from(chapter).unwrap_or(0));
    if offset == 0 {
        g.chapters.clear();
    }
}

/// Push the next bytes of the book; returns how many were used (it stops
/// when a sentence is ready: read it, then push the rest). -1 for NULL.
///
/// # Safety
/// `data` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_book_push(data: *const u8, len: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    if data.is_null() || len < 0 {
        return -1;
    }
    let b = unsafe { core::slice::from_raw_parts(data, len as usize) };
    g.book.push(b) as c_int
}

/// End of the book file: the last sentence becomes ready.
#[no_mangle]
pub extern "C" fn sbx_morse_book_finish() {
    let Some(g) = st() else { return };
    g.book.finish();
}

/// The ready sentence: text to `out`, file offset of its start to `start`
/// (save it to resume), chapter and whether it is a heading. Length; 0
/// none ready; -1 `cap` too small (the sentence is kept).
///
/// # Safety
/// `out` has room for `cap` bytes; other pointers are NULL or valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_book_sentence(
    out: *mut c_char,
    cap: c_int,
    start: *mut u64,
    chapter: *mut c_int,
    heading: *mut c_int,
) -> c_int {
    let Some(g) = st() else { return -1 };
    if out.is_null() || cap <= morse_trainer::book::MAX_SENTENCE as c_int {
        return -1;
    }
    let Some(s) = g.book.take() else {
        unsafe { put("", out, cap) };
        return 0;
    };
    g.chapters.note(&s);
    unsafe {
        set_out(start, s.start);
        set_out(chapter, s.chapter as c_int);
        set_out(heading, s.heading as c_int);
        put(s.text.as_str(), out, cap)
    }
}

/// Where to resume to play `n` sentences back (0 = the last one again).
/// 0, or -1 when not remembered.
///
/// # Safety
/// `start` and `chapter` are NULL or valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_book_back(
    n: c_int,
    start: *mut u64,
    chapter: *mut c_int,
) -> c_int {
    let Some(g) = st() else { return -1 };
    match usize::try_from(n).ok().and_then(|n| g.book.back(n)) {
        Some(m) => {
            unsafe {
                set_out(start, m.start);
                set_out(chapter, m.chapter as c_int);
            }
            0
        }
        None => -1,
    }
}

/// Where chapter `chapter` starts, if read through once since the book was
/// started at offset 0. 0, or -1.
///
/// # Safety
/// `start` is NULL or valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_book_chapter(chapter: c_int, start: *mut u64) -> c_int {
    let Some(g) = st() else { return -1 };
    match u16::try_from(chapter).ok().and_then(|c| g.chapters.find(c)) {
        Some(m) => {
            unsafe { set_out(start, m.start) };
            0
        }
        None => -1,
    }
}

/// Start (or resume) a book like `sbx_morse_book_start`, saying whether
/// the sentence there starts a paragraph (`para` from a saved mark or
/// `sbx_morse_book_back_para`).
#[no_mangle]
pub extern "C" fn sbx_morse_book_start_para(offset: u64, chapter: c_int, para: c_int) {
    let Some(g) = st() else { return };
    g.book
        .start_at_para(offset, u16::try_from(chapter).unwrap_or(0), para != 0);
    if offset == 0 {
        g.chapters.clear();
    }
}

/// Pause (1) or go on (0): while paused no sentence is given out.
#[no_mangle]
pub extern "C" fn sbx_morse_book_pause(paused: c_int) {
    let Some(g) = st() else { return };
    g.book.set_paused(paused != 0);
}

/// 1 paused, 0 playing.
#[no_mangle]
pub extern "C" fn sbx_morse_book_paused() -> c_int {
    let Some(g) = st() else { return -1 };
    g.book.paused() as c_int
}

/// 1 when the sentence last read starts a paragraph.
#[no_mangle]
pub extern "C" fn sbx_morse_book_paragraph() -> c_int {
    let Some(g) = st() else { return -1 };
    g.book.paragraph() as c_int
}

/// Where to resume to skip back a paragraph: the start of the current
/// paragraph, or of the previous one when the last sentence read is a
/// paragraph's first (the oldest remembered sentence when further back).
/// 0, or -1 when nothing was read yet.
///
/// # Safety
/// Each pointer is NULL or valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_book_back_para(
    start: *mut u64,
    chapter: *mut c_int,
    para: *mut c_int,
) -> c_int {
    let Some(g) = st() else { return -1 };
    match g.book.back_paragraph() {
        Some((m, p)) => {
            unsafe {
                set_out(start, m.start);
                set_out(chapter, m.chapter as c_int);
                set_out(para, p as c_int);
            }
            0
        }
        None => -1,
    }
}

/// Bytes of a saved place (`sbx_morse_book_mark_save`).
#[no_mangle]
pub extern "C" fn sbx_morse_book_mark_bytes() -> c_int {
    MARK_BYTES as c_int
}

/// Save where playing is now (the last sentence read, to play it again on
/// resume). Length, or -1 (nothing read yet, `cap` too small).
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_book_mark_save(out: *mut u8, cap: c_int) -> c_int {
    let Some(g) = st() else { return -1 };
    let Some((m, p)) = g.book.current() else {
        return -1;
    };
    unsafe { mark_out(m, p, out, cap) }
}

/// A place given as offset, chapter and paragraph flag (from
/// `sbx_morse_book_back` or `_back_para`) as saved bytes. Length or -1.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_book_mark_encode(
    start: u64,
    chapter: c_int,
    para: c_int,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    let Ok(chapter) = u16::try_from(chapter) else {
        return -1;
    };
    unsafe { mark_out(Mark { start, chapter }, para != 0, out, cap) }
}

unsafe fn mark_out(m: Mark, para: bool, out: *mut u8, cap: c_int) -> c_int {
    if out.is_null() || cap < MARK_BYTES as c_int {
        return -1;
    }
    unsafe { core::slice::from_raw_parts_mut(out, MARK_BYTES) }.copy_from_slice(&m.to_bytes(para));
    MARK_BYTES as c_int
}

/// Read a saved place: 0 with the offset, chapter and paragraph flag (then
/// `sbx_morse_book_start_para`), or -1 for a damaged or newer record.
///
/// # Safety
/// `buf` points to `len` bytes; the other pointers are NULL or valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_book_mark_load(
    buf: *const u8,
    len: c_int,
    start: *mut u64,
    chapter: *mut c_int,
    para: *mut c_int,
) -> c_int {
    if buf.is_null() || len < 0 {
        return -1;
    }
    let data = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    match Mark::from_bytes(data) {
        Some((m, p)) => {
            unsafe {
                set_out(start, m.start);
                set_out(chapter, m.chapter as c_int);
                set_out(para, p as c_int);
            }
            0
        }
        None => -1,
    }
}

#[repr(C)]
#[derive(Clone, Copy, Default, Debug)]
pub struct SbxMorseTiming {
    pub wpm: c_int,
    pub char_wpm: c_int,
    pub weight: c_int,
    pub extra_char_dits: c_int,
    pub extra_word_dits: c_int,
    pub pitch_hz: c_int,
    pub rise_ms: c_int,
    pub volume: c_int,
}

/// The sidetone timing the book plays at, from the trainer settings (pass
/// the first five to `sbx_cw_sidetone_set_timing`). 0, or -1 for NULL.
///
/// # Safety
/// `out` points to a struct.
#[no_mangle]
pub unsafe extern "C" fn sbx_morse_book_timing(out: *mut SbxMorseTiming) -> c_int {
    let Some(g) = st() else { return -1 };
    if out.is_null() {
        return -1;
    }
    let t = timing(&g.s);
    unsafe {
        *out = SbxMorseTiming {
            wpm: t.wpm as c_int,
            char_wpm: t.char_wpm as c_int,
            weight: t.weight as c_int,
            extra_char_dits: t.extra_char_dits as c_int,
            extra_word_dits: t.extra_word_dits as c_int,
            pitch_hz: t.pitch_hz as c_int,
            rise_ms: t.rise_ms as c_int,
            volume: t.volume as c_int,
        };
    }
    0
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::cw_if;
    use std::sync::Mutex;

    pub(crate) static LOCK: Mutex<()> = Mutex::new(());

    /// A work area lent for one test, taken back (done) when dropped, also
    /// when the test fails.
    pub(crate) struct Lent(Vec<u8>);

    impl Lent {
        pub(crate) fn new() -> Self {
            let mut v = vec![0u8; sbx_morse_work_size() as usize];
            let r = unsafe { sbx_morse_work_init(v.as_mut_ptr().cast(), v.len() as u32) };
            assert_eq!(r, 0);
            Lent(v)
        }
    }

    impl Drop for Lent {
        fn drop(&mut self) {
            sbx_morse_work_done();
            // The memory is the caller's again: spoil it, so a later use
            // of it by the trainer would show.
            self.0.fill(0xEE);
        }
    }

    fn buf() -> [c_char; 256] {
        [0; 256]
    }
    fn s(b: &[c_char; 256]) -> String {
        unsafe { CStr::from_ptr(b.as_ptr()) }
            .to_str()
            .unwrap()
            .to_string()
    }

    #[test]
    fn settings_through_the_interface() {
        let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        let _w = Lent::new();
        sbx_morse_defaults();
        assert_eq!(sbx_morse_set(1, 25), 0);
        assert_eq!(sbx_morse_get(1), 25);
        assert_eq!(sbx_morse_set(1, 61), -2);
        assert_eq!(sbx_morse_set(1, -5), -2);
        assert_eq!(sbx_morse_set(99, 1), -1);
        assert_eq!(sbx_morse_set(2, 20), -3, "char wpm below wpm");
        assert_eq!(sbx_morse_get(99), -1);
        let (mut lo, mut hi, mut st_, mut z) = (0, 0, 0, 0);
        assert_eq!(
            unsafe { sbx_morse_setting_range(4, &mut lo, &mut hi, &mut st_, &mut z) },
            0
        );
        assert_eq!((lo, hi, st_, z), (300, 1200, 10, 0));
        let mut b = [0u8; 512];
        let n = unsafe { sbx_morse_settings_save(b.as_mut_ptr(), 512) };
        assert_eq!(n, sbx_morse_settings_bytes());
        sbx_morse_defaults();
        assert_eq!(unsafe { sbx_morse_settings_load(b.as_ptr(), n) }, 0);
        assert_eq!(sbx_morse_get(1), 25);
        b[7] ^= 1;
        assert_eq!(unsafe { sbx_morse_settings_load(b.as_ptr(), n) }, 2);
        assert_eq!(sbx_morse_get(1), 20, "damaged file: defaults");
        assert_eq!(sbx_morse_snap_store(3), 0);
        sbx_morse_set(1, 30);
        assert_eq!(sbx_morse_snap_recall(3), 0);
        assert_eq!(sbx_morse_get(1), 20);
        assert_eq!(sbx_morse_snap_recall(4), -1);
        assert_eq!(unsafe { sbx_morse_set_call(c"K1ABC".as_ptr()) }, 0);
        assert_eq!(unsafe { sbx_morse_set_call(c"k1 abc".as_ptr()) }, -1);
        assert_eq!(sbx_morse_set_practice(0), -1);
    }

    #[test]
    fn generator_file_and_echo() {
        let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        let _w = Lent::new();
        sbx_morse_defaults();
        let mut b = buf();
        assert_eq!(sbx_morse_gen_start(99, 1, 0), -1);
        assert_eq!(sbx_morse_gen_start(2, 1, 0), 0);
        let n = unsafe { sbx_morse_gen_next(b.as_mut_ptr(), 256) };
        assert!(n > 0);
        let word = s(&b);
        let mut r = buf();
        unsafe { sbx_morse_gen_repeat(r.as_mut_ptr(), 256) };
        assert_eq!(s(&r), word);
        // Training file: bad then good.
        let bad = b"OK\nNO#\n";
        assert_eq!(
            unsafe { sbx_morse_file_lend(bad.as_ptr(), bad.len() as c_int) },
            -6
        );
        assert_eq!(sbx_morse_file_error_line(), 2);
        let good: &'static [u8] = b"K1ABC\nN0CALL\n";
        assert_eq!(
            unsafe { sbx_morse_file_lend(good.as_ptr(), good.len() as c_int) },
            2
        );
        sbx_morse_gen_start(10, 1, 0);
        unsafe { sbx_morse_gen_next(b.as_mut_ptr(), 256) };
        assert_eq!(s(&b), "K1ABC");
        sbx_morse_file_release();
        unsafe { sbx_morse_gen_next(b.as_mut_ptr(), 256) };
        assert_eq!(s(&b), "", "released: nothing");
        // Echo.
        sbx_morse_echo_start();
        assert_eq!(unsafe { sbx_morse_echo_answer(c"X".as_ptr()) }, -1);
        assert_eq!(unsafe { sbx_morse_echo_prompt(c"PARIS".as_ptr()) }, 0);
        assert_eq!(unsafe { sbx_morse_echo_answer(c"PARIZ".as_ptr()) }, 0);
        assert_eq!(unsafe { sbx_morse_echo_answer(c"paris".as_ptr()) }, 1);
        // Too small an output buffer.
        sbx_morse_gen_start(9, 1, 0);
        assert_eq!(unsafe { sbx_morse_gen_next(b.as_mut_ptr(), 1) }, -1);
    }

    #[test]
    fn paddle_keys_text_back() {
        let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        let _w = Lent::new();
        sbx_morse_defaults();
        sbx_morse_set(1, 20);
        sbx_morse_key_start();
        // Dah paddle held for the length of three dahs: "O".
        let mut tone = 0;
        for t in 0..2000 {
            tone += sbx_morse_key_tick(0, (t < 600) as c_int);
        }
        sbx_morse_key_flush();
        assert!(tone > 400);
        let mut b = buf();
        unsafe { sbx_morse_key_read(b.as_mut_ptr(), 256) };
        assert_eq!(s(&b).trim(), "O");
    }

    #[test]
    fn qso_games_book_progress() {
        let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        let _w = Lent::new();
        sbx_morse_defaults();
        unsafe { sbx_morse_set_call(c"K1ABC".as_ptr()) };
        let mut b = buf();
        sbx_morse_qso_start(5, 1);
        unsafe { sbx_morse_qso_reply(b.as_mut_ptr(), 256) };
        assert!(s(&b).starts_with("CQ"));
        unsafe { sbx_morse_qso_hear(c"K1ABC".as_ptr()) };
        unsafe { sbx_morse_qso_reply(b.as_mut_ptr(), 256) };
        assert!(s(&b).starts_with("K1ABC"));
        assert_eq!(sbx_morse_qso_state(), 0);

        sbx_morse_game_start(3);
        for _ in 0..50 {
            sbx_morse_game_tick(100);
        }
        let mut hit = 0;
        for i in 0..8 {
            let (mut x, mut y) = (0, 0);
            if unsafe { sbx_morse_game_letter(i, b.as_mut_ptr(), 256, &mut x, &mut y) } == 1 {
                assert!((0..=1000).contains(&x) && (0..=1000).contains(&y));
                if unsafe { sbx_morse_game_key(b.as_ptr()) } > 0 {
                    hit += 1;
                }
            }
        }
        assert!(hit > 0);
        assert_eq!(
            unsafe {
                sbx_morse_game_letter(
                    8,
                    b.as_mut_ptr(),
                    256,
                    core::ptr::null_mut(),
                    core::ptr::null_mut(),
                )
            },
            -1
        );
        let (mut a, mut c) = (0, 0);
        assert_eq!(
            unsafe { sbx_morse_game_event(&mut a, &mut c) },
            1,
            "first event: a spawn"
        );
        assert!(sbx_morse_record_scores() & 1 == 1);
        assert!(sbx_morse_best(0) > 0);

        sbx_morse_chain_start(1);
        unsafe { sbx_morse_chain_prompt(b.as_mut_ptr(), 256) };
        assert_eq!(unsafe { sbx_morse_chain_answer(b.as_ptr()) }, 1);
        assert_eq!(unsafe { sbx_morse_chain_answer(c"?????".as_ptr()) }, 0);

        sbx_morse_pile_start(2);
        assert_eq!(sbx_morse_pile_count(), 2);
        unsafe {
            sbx_morse_pile_caller(
                0,
                b.as_mut_ptr(),
                256,
                core::ptr::null_mut(),
                core::ptr::null_mut(),
                core::ptr::null_mut(),
                core::ptr::null_mut(),
            )
        };
        let mut who = -1;
        assert_eq!(unsafe { sbx_morse_pile_answer(b.as_ptr(), &mut who) }, 1);
        assert_eq!(who, 0);

        let book = b"CHAPTER 1\nHello there. Bye.\n";
        sbx_morse_book_start(0, 0);
        let mut at = 0usize;
        let mut got = Vec::new();
        let (mut start, mut ch, mut hd) = (0u64, 0, 0);
        while at < book.len() {
            at += unsafe { sbx_morse_book_push(book[at..].as_ptr(), (book.len() - at) as c_int) }
                as usize;
            if unsafe { sbx_morse_book_sentence(b.as_mut_ptr(), 256, &mut start, &mut ch, &mut hd) }
                > 0
            {
                got.push((s(&b), start, ch, hd));
            }
        }
        sbx_morse_book_finish();
        if unsafe { sbx_morse_book_sentence(b.as_mut_ptr(), 256, &mut start, &mut ch, &mut hd) } > 0
        {
            got.push((s(&b), start, ch, hd));
        }
        assert_eq!(
            got,
            [
                ("CHAPTER 1".into(), 0, 1, 1),
                ("HELLO THERE.".into(), 10, 1, 0),
                ("BYE.".into(), 23, 1, 0)
            ]
        );
        let mut cs = 0u64;
        assert_eq!(unsafe { sbx_morse_book_chapter(1, &mut cs) }, 0);
        assert_eq!(cs, 0);

        let mut pb = [0u8; 1024];
        let n = unsafe { sbx_morse_progress_save(pb.as_mut_ptr(), 1024) };
        assert_eq!(n, sbx_morse_progress_bytes());
        sbx_morse_reset_scores();
        assert_eq!(sbx_morse_best(0), 0);
        assert_eq!(unsafe { sbx_morse_progress_load(pb.as_ptr(), n) }, 0);
        assert!(sbx_morse_best(0) > 0);
        assert_eq!(unsafe { sbx_morse_progress_load(pb.as_ptr(), n - 1) }, -1);
    }

    #[test]
    fn game_save_qso_check_book_marks() {
        let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        let _w = Lent::new();
        sbx_morse_defaults();
        unsafe { sbx_morse_set_call(c"K1ABC".as_ptr()) };
        let mut b = buf();
        // Game: play, save, resume, accuracy.
        let mut save = [0u8; 64];
        assert_eq!(
            unsafe { sbx_morse_game_save(save.as_mut_ptr(), 64) },
            -1,
            "no game yet"
        );
        sbx_morse_game_start(4);
        for _ in 0..60 {
            sbx_morse_game_tick(100);
            for i in 0..8 {
                if unsafe {
                    sbx_morse_game_letter(
                        i,
                        b.as_mut_ptr(),
                        256,
                        core::ptr::null_mut(),
                        core::ptr::null_mut(),
                    )
                } == 1
                {
                    unsafe { sbx_morse_game_key(b.as_ptr()) };
                }
            }
        }
        let (mut h, mut w, mut l, mut r) = (0, 0, 0, 0);
        assert_eq!(
            unsafe { sbx_morse_game_accuracy(&mut h, &mut w, &mut l, &mut r) },
            1000
        );
        assert!(h > 0 && w == 0 && l == 0 && r == h);
        assert_eq!(sbx_morse_game_save_bytes(), 64);
        assert_eq!(unsafe { sbx_morse_game_save(save.as_mut_ptr(), 63) }, -1);
        assert_eq!(unsafe { sbx_morse_game_save(save.as_mut_ptr(), 64) }, 64);
        let (mut s1, mut li, mut lv) = (0, 0, 0);
        unsafe { sbx_morse_game_status(&mut s1, &mut li, &mut lv) };
        sbx_morse_game_start(9);
        assert_eq!(unsafe { sbx_morse_game_load(save.as_ptr(), 64) }, 0);
        let (mut s2, mut li2, mut lv2) = (0, 0, 0);
        unsafe { sbx_morse_game_status(&mut s2, &mut li2, &mut lv2) };
        assert_eq!((s1, li, lv), (s2, li2, lv2));
        save[10] ^= 4;
        assert_eq!(unsafe { sbx_morse_game_load(save.as_ptr(), 64) }, -1);
        unsafe { sbx_morse_game_status(&mut s2, core::ptr::null_mut(), core::ptr::null_mut()) };
        assert_eq!(s2, s1, "a refused record keeps the game");
        // QSO: copy check of the bot's over.
        sbx_morse_qso_start(3, 1);
        let mut call = buf();
        unsafe { sbx_morse_qso_call(call.as_mut_ptr(), 256) };
        let msg = std::ffi::CString::new(format!("{} DE K1ABC K", s(&call))).unwrap();
        unsafe { sbx_morse_qso_hear(msg.as_ptr()) };
        unsafe { sbx_morse_qso_reply(b.as_mut_ptr(), 256) };
        let facts = sbx_morse_qso_facts();
        assert!(facts > 0);
        let mut chk = SbxMorseQsoCheck::default();
        assert_eq!(unsafe { sbx_morse_qso_check(b.as_ptr(), &mut chk) }, 0);
        assert_eq!((chk.sent, chk.right, chk.copy.errors), (facts, facts, 0));
        assert_eq!(unsafe { sbx_morse_qso_check(c"".as_ptr(), &mut chk) }, 0);
        assert_eq!(chk.right, 0);
        assert!(unsafe { sbx_morse_qso_fact(1, b.as_mut_ptr(), 256) } > 0);
        assert_eq!(s(&b), s(&call));
        assert_eq!(
            unsafe { sbx_morse_qso_fact(3, b.as_mut_ptr(), 256) },
            -1,
            "one fact at a time"
        );
        // Book: pause, paragraphs, marks, timing.
        let text = b"One a. One b.\n\nTwo a. Two b.\n";
        sbx_morse_book_start(0, 0);
        let mut at = 0usize;
        let mut paras = Vec::new();
        let (mut st_, mut ch, mut hd) = (0u64, 0, 0);
        sbx_morse_book_pause(1);
        at += unsafe { sbx_morse_book_push(text.as_ptr(), text.len() as c_int) } as usize;
        assert_eq!(
            unsafe { sbx_morse_book_sentence(b.as_mut_ptr(), 256, &mut st_, &mut ch, &mut hd) },
            0,
            "paused"
        );
        assert_eq!(sbx_morse_book_paused(), 1);
        sbx_morse_book_pause(0);
        loop {
            if unsafe { sbx_morse_book_sentence(b.as_mut_ptr(), 256, &mut st_, &mut ch, &mut hd) }
                > 0
            {
                paras.push((s(&b), sbx_morse_book_paragraph()));
                continue;
            }
            if at >= text.len() {
                sbx_morse_book_finish();
                if unsafe {
                    sbx_morse_book_sentence(b.as_mut_ptr(), 256, &mut st_, &mut ch, &mut hd)
                } > 0
                {
                    paras.push((s(&b), sbx_morse_book_paragraph()));
                }
                break;
            }
            at += unsafe { sbx_morse_book_push(text[at..].as_ptr(), (text.len() - at) as c_int) }
                as usize;
        }
        assert_eq!(
            paras,
            [
                ("ONE A.".into(), 1),
                ("ONE B.".into(), 0),
                ("TWO A.".into(), 1),
                ("TWO B.".into(), 0)
            ]
        );
        let (mut ps, mut pc, mut pp) = (0u64, 0, 0);
        assert_eq!(
            unsafe { sbx_morse_book_back_para(&mut ps, &mut pc, &mut pp) },
            0
        );
        assert_eq!((ps, pp), (15, 1), "start of the current paragraph");
        let mut mk = [0u8; 32];
        assert_eq!(
            unsafe { sbx_morse_book_mark_save(mk.as_mut_ptr(), 32) },
            sbx_morse_book_mark_bytes()
        );
        let (mut ms, mut mc, mut mp) = (0u64, 0, 0);
        assert_eq!(
            unsafe { sbx_morse_book_mark_load(mk.as_ptr(), 20, &mut ms, &mut mc, &mut mp) },
            0
        );
        assert_eq!((ms, mp), (22, 0));
        assert_eq!(
            unsafe { sbx_morse_book_mark_encode(ps, pc, pp, mk.as_mut_ptr(), 32) },
            20
        );
        assert_eq!(
            unsafe { sbx_morse_book_mark_load(mk.as_ptr(), 20, &mut ms, &mut mc, &mut mp) },
            0
        );
        assert_eq!((ms, mp), (15, 1));
        mk[5] ^= 1;
        assert_eq!(
            unsafe { sbx_morse_book_mark_load(mk.as_ptr(), 20, &mut ms, &mut mc, &mut mp) },
            -1
        );
        sbx_morse_set(1, 12);
        sbx_morse_set(2, 20);
        let mut t = SbxMorseTiming::default();
        assert_eq!(unsafe { sbx_morse_book_timing(&mut t) }, 0);
        assert_eq!((t.wpm, t.char_wpm), (12, 20));
        assert_eq!((t.weight, t.extra_char_dits, t.extra_word_dits), (50, 0, 0));
        assert_eq!(unsafe { sbx_morse_book_timing(core::ptr::null_mut()) }, -1);
    }

    #[test]
    fn never_transmits() {
        let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        let _w = Lent::new();
        let _k = cw_if::tests::LOCK.lock().unwrap_or_else(|e| e.into_inner());
        cw_if::sbx_cw_abort();
        // Behaviour: driving every part of the trainer leaves the transmit
        // keyer idle, key up and PTT released.
        sbx_morse_defaults();
        unsafe { sbx_morse_set_call(c"N0CALL".as_ptr()) };
        sbx_morse_key_start();
        sbx_morse_gen_start(9, 1, 0);
        sbx_morse_qso_start(1, 1);
        sbx_morse_game_start(1);
        sbx_morse_pile_start(1);
        sbx_morse_chain_start(1);
        let mut b = buf();
        for t in 0..5000 {
            sbx_morse_key_tick((t % 300 < 100) as c_int, (t % 500 < 200) as c_int);
            if t % 100 == 0 {
                unsafe {
                    sbx_morse_gen_next(b.as_mut_ptr(), 256);
                    sbx_morse_qso_hear(b.as_ptr());
                    sbx_morse_pile_answer(b.as_ptr(), core::ptr::null_mut());
                }
                sbx_morse_game_tick(100);
                let mut chk = SbxMorseQsoCheck::default();
                let mut g = [0u8; 64];
                unsafe {
                    sbx_morse_qso_check(b.as_ptr(), &mut chk);
                    sbx_morse_game_save(g.as_mut_ptr(), 64);
                    sbx_morse_game_load(g.as_ptr(), 64);
                }
                sbx_morse_book_pause((t % 200 == 0) as c_int);
            }
            assert_eq!(cw_if::sbx_cw_busy(), 0);
            assert_eq!(cw_if::sbx_cw_ptt(), 0);
        }
        // Source: this file's code (before its tests) names no transmit
        // keyer, key line, PTT, transmit guard or radio transmit call.
        let src = include_str!("morse_if.rs");
        let code: String = src
            .split("#[cfg(test)]")
            .next()
            .unwrap()
            .lines()
            .filter(|l| !l.trim_start().starts_with("//"))
            .collect();
        for bad in [
            "cw_if",
            "sbx_cw_",
            "ptt",
            "tx_guard",
            "txg_",
            "radio_tx",
            "Keyer::",
            "gen_tx",
            "transmit(",
        ] {
            assert!(
                !code.to_lowercase().contains(&bad.to_lowercase()),
                "trainer code mentions {bad}"
            );
        }
        // The trainer crate itself has no transmit path either.
        let crate_src = [
            include_str!("../../morse_trainer/src/lib.rs"),
            include_str!("../../morse_trainer/src/gen.rs"),
            include_str!("../../morse_trainer/src/echo.rs"),
            include_str!("../../morse_trainer/src/qso.rs"),
            include_str!("../../morse_trainer/src/game.rs"),
            include_str!("../../morse_trainer/src/chain.rs"),
            include_str!("../../morse_trainer/src/pileup.rs"),
            include_str!("../../morse_trainer/src/book.rs"),
            include_str!("../../morse_trainer/src/copy.rs"),
            include_str!("../../morse_trainer/src/progress.rs"),
            include_str!("../../morse_trainer/src/settings.rs"),
            include_str!("../../morse_trainer/src/file.rs"),
            include_str!("../../morse_trainer/src/content.rs"),
            include_str!("../../morse_trainer/src/chars.rs"),
            include_str!("../../morse_trainer/src/util.rs"),
        ];
        for src in crate_src {
            let code: String = src
                .lines()
                .filter(|l| !l.trim_start().starts_with("//"))
                .collect();
            for bad in ["ptt", "tx_guard", "radio_tx", "keyer::Keyer", "sbx_cw_send"] {
                assert!(!code.contains(bad), "morse_trainer mentions {bad}");
            }
        }
    }

    /// Every call that needs the state, made with no work area lent:
    /// each gives its "none" value and writes nothing to its outputs.
    fn all_refuse() {
        let mut b = [0x55 as c_char; 256];
        let mut u = [0xAAu8; 512];
        let good = b"K1ABC\nN0CALL\n";
        let mut i1 = 77;
        let mut i2 = 77;
        let mut i3 = 77;
        let mut i4 = 77;
        let mut w = 77u64;
        let untouched = |b: &[c_char; 256], u: &[u8; 512]| {
            b.iter().all(|&c| c == 0x55) && u.iter().all(|&x| x == 0xAA)
        };
        unsafe {
            sbx_morse_defaults();
            assert_eq!(sbx_morse_set(1, 25), -1);
            assert_eq!(sbx_morse_get(1), -1);
            assert_eq!(sbx_morse_set_practice(1), -1);
            assert_eq!(sbx_morse_get_practice(), 0);
            assert_eq!(sbx_morse_set_call(c"K1ABC".as_ptr()), -1);
            assert_eq!(sbx_morse_set_name(c"BOB".as_ptr()), -1);
            assert_eq!(sbx_morse_settings_save(u.as_mut_ptr(), 512), -1);
            assert_eq!(sbx_morse_settings_load(u.as_ptr(), 64), -1);
            assert_eq!(sbx_morse_snap_store(0), -1);
            assert_eq!(sbx_morse_snap_recall(0), -1);
            assert_eq!(sbx_morse_snap_delete(0), -1);
            assert_eq!(sbx_morse_snaps_save(u.as_mut_ptr(), 512), -1);
            assert_eq!(sbx_morse_snaps_load(u.as_ptr(), 64), -1);
            assert_eq!(sbx_morse_gen_start(2, 1, 0), -1);
            assert_eq!(sbx_morse_gen_next(b.as_mut_ptr(), 256), -1);
            assert_eq!(sbx_morse_gen_repeat(b.as_mut_ptr(), 256), -1);
            assert_eq!(sbx_morse_gen_file_line(), -1);
            assert_eq!(sbx_morse_gen_seek_line(0), -1);
            assert_eq!(sbx_morse_file_lend(good.as_ptr(), good.len() as c_int), -1);
            assert_eq!(sbx_morse_file_error_line(), 0);
            sbx_morse_file_release();
            sbx_morse_echo_start();
            assert_eq!(sbx_morse_echo_prompt(c"PARIS".as_ptr()), -1);
            assert_eq!(sbx_morse_echo_answer(c"PARIS".as_ptr()), -1);
            assert_eq!(sbx_morse_echo_wpm(), -1);
            sbx_morse_key_start();
            assert_eq!(sbx_morse_key_tick(1, 1), 0, "no tone");
            sbx_morse_key_flush();
            assert_eq!(sbx_morse_key_read(b.as_mut_ptr(), 256), -1);
            let mut cp = SbxMorseCopy {
                sent: 77,
                ..Default::default()
            };
            assert_eq!(
                sbx_morse_copy_score(c"AB".as_ptr(), c"AB".as_ptr(), &mut cp),
                -1
            );
            assert_eq!(cp.sent, 77);
            sbx_morse_qso_start(1, 1);
            assert_eq!(sbx_morse_qso_hear(c"CQ".as_ptr()), -1);
            assert_eq!(sbx_morse_qso_reply(b.as_mut_ptr(), 256), -1);
            assert_eq!(sbx_morse_qso_wpm(), -1);
            assert_eq!(sbx_morse_qso_state(), -1);
            assert_eq!(sbx_morse_qso_call(b.as_mut_ptr(), 256), -1);
            assert_eq!(sbx_morse_qso_facts(), -1);
            assert_eq!(sbx_morse_qso_fact(1, b.as_mut_ptr(), 256), -1);
            let mut qc = SbxMorseQsoCheck {
                sent: 77,
                ..Default::default()
            };
            assert_eq!(sbx_morse_qso_check(c"K1ABC".as_ptr(), &mut qc), -1);
            assert_eq!(qc.sent, 77);
            sbx_morse_game_start(1);
            sbx_morse_game_tick(100);
            assert_eq!(sbx_morse_game_key(c"E".as_ptr()), -1);
            assert_eq!(
                sbx_morse_game_letter(0, b.as_mut_ptr(), 256, &mut i1, &mut i2),
                -1
            );
            assert_eq!(sbx_morse_game_event(&mut i1, &mut i2), 0, "no event");
            assert_eq!(sbx_morse_game_status(&mut i1, &mut i2, &mut i3), -1);
            assert_eq!(sbx_morse_game_save(u.as_mut_ptr(), 512), -1);
            assert_eq!(
                sbx_morse_game_accuracy(&mut i1, &mut i2, &mut i3, &mut i4),
                -1
            );
            sbx_morse_chain_start(1);
            assert_eq!(sbx_morse_chain_prompt(b.as_mut_ptr(), 256), -1);
            assert_eq!(sbx_morse_chain_answer(c"E".as_ptr()), -1);
            assert_eq!(sbx_morse_chain_score(), -1);
            sbx_morse_pile_start(1);
            assert_eq!(sbx_morse_pile_count(), -1);
            assert_eq!(
                sbx_morse_pile_caller(0, b.as_mut_ptr(), 256, &mut i1, &mut i2, &mut i3, &mut i4),
                -1
            );
            assert_eq!(sbx_morse_pile_answer(c"K1ABC".as_ptr(), &mut i1), -1);
            assert_eq!(sbx_morse_pile_score(), -1);
            assert_eq!(sbx_morse_record_scores(), 0, "no new best");
            assert_eq!(sbx_morse_best(0), -1);
            sbx_morse_reset_scores();
            sbx_morse_reset_stats();
            assert_eq!(sbx_morse_char_stats(0, &mut i1, &mut i2), -1);
            assert_eq!(sbx_morse_set_koch_level(1), -1);
            assert_eq!(sbx_morse_koch_level(), -1);
            sbx_morse_add_minutes(5);
            assert_eq!(sbx_morse_progress_save(u.as_mut_ptr(), 512), -1);
            assert_eq!(sbx_morse_progress_load(u.as_ptr(), 64), -1);
            sbx_morse_book_start(0, 0);
            assert_eq!(sbx_morse_book_push(good.as_ptr(), good.len() as c_int), -1);
            sbx_morse_book_finish();
            assert_eq!(
                sbx_morse_book_sentence(b.as_mut_ptr(), 256, &mut w, &mut i1, &mut i2),
                -1
            );
            assert_eq!(sbx_morse_book_back(0, &mut w, &mut i1), -1);
            assert_eq!(sbx_morse_book_chapter(1, &mut w), -1);
            sbx_morse_book_start_para(0, 0, 1);
            sbx_morse_book_pause(1);
            assert_eq!(sbx_morse_book_paused(), -1);
            assert_eq!(sbx_morse_book_paragraph(), -1);
            assert_eq!(sbx_morse_book_back_para(&mut w, &mut i1, &mut i2), -1);
            assert_eq!(sbx_morse_book_mark_save(u.as_mut_ptr(), 512), -1);
            let mut t = SbxMorseTiming {
                wpm: 77,
                ..Default::default()
            };
            assert_eq!(sbx_morse_book_timing(&mut t), -1);
            assert_eq!(t.wpm, 77);
        }
        assert!(untouched(&b, &u), "an output written with no work area");
        assert_eq!(
            (i1, i2, i3, i4, w),
            (77, 77, 77, 77, 77),
            "an output written with no work area"
        );
        // What needs no state works either way.
        assert!(sbx_morse_settings_count() > 0 && sbx_morse_chars() > 0);
        assert_eq!(sbx_morse_settings_bytes(), Settings::BYTES as c_int);
        assert!(unsafe { sbx_morse_char(0, b.as_mut_ptr(), 256) } > 0);
    }

    #[test]
    fn no_work_area_every_call_refuses() {
        let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        sbx_morse_work_done();
        all_refuse();
        // A saved game is refused too (made while an area was lent).
        let mut save = [0u8; 64];
        {
            let _w = Lent::new();
            sbx_morse_game_start(4);
            assert_eq!(unsafe { sbx_morse_game_save(save.as_mut_ptr(), 64) }, 64);
        }
        assert_eq!(unsafe { sbx_morse_game_load(save.as_ptr(), 64) }, -1);
        assert_eq!(sbx_morse_game_save_bytes(), 64);
    }

    #[test]
    fn lent_works_and_done_refuses_again() {
        let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        let n = sbx_morse_work_size() as usize;
        assert!((RAM_BYTES..24 * 1024).contains(&n));
        // Refused: NULL, one byte short, a second area while one is lent;
        // nothing is lent after a refusal.
        let mut mem = vec![0u8; n + 8];
        assert_eq!(
            unsafe { sbx_morse_work_init(core::ptr::null_mut(), n as u32) },
            -1
        );
        assert_eq!(
            unsafe { sbx_morse_work_init(mem.as_mut_ptr().cast(), n as u32 - 1) },
            -2
        );
        assert_eq!(sbx_morse_get(1), -1);
        // Any alignment: an odd address works.
        let p = unsafe { mem.as_mut_ptr().add(1) }.cast::<c_void>();
        assert_eq!(unsafe { sbx_morse_work_init(p, n as u32) }, 0);
        let mut other = vec![0u8; n];
        assert_eq!(
            unsafe { sbx_morse_work_init(other.as_mut_ptr().cast(), n as u32) },
            -3
        );
        // Works: defaults, a setting kept, a training file lent.
        assert_eq!(sbx_morse_get(1), 20);
        assert_eq!(sbx_morse_set(1, 25), 0);
        assert_eq!(sbx_morse_get(1), 25);
        let good: &'static [u8] = b"K1ABC\nN0CALL\n";
        assert_eq!(
            unsafe { sbx_morse_file_lend(good.as_ptr(), good.len() as c_int) },
            2
        );
        sbx_morse_key_start();
        let tone: c_int = (0..200).map(|_| sbx_morse_key_tick(1, 0)).sum();
        assert!(tone > 0, "the paddle sounds with an area lent");
        // Done: refused again everywhere, and the memory is the caller's.
        sbx_morse_work_done();
        all_refuse();
        sbx_morse_work_done(); // twice: nothing
        mem.fill(0xEE);
        assert_eq!(sbx_morse_get(1), -1, "the old memory is not read");
        // Lent again: a fresh start (defaults, no file).
        assert_eq!(
            unsafe { sbx_morse_work_init(other.as_mut_ptr().cast(), n as u32) },
            0
        );
        assert_eq!(sbx_morse_get(1), 20);
        assert_eq!(sbx_morse_gen_start(10, 1, 0), 0);
        let mut b = buf();
        assert_eq!(
            unsafe { sbx_morse_gen_next(b.as_mut_ptr(), 256) },
            0,
            "no file lent in the new area"
        );
        sbx_morse_work_done();
    }

    #[test]
    fn every_call_that_uses_the_state_checks_for_it_first() {
        // Source: each exported function that reaches the state does so
        // through the let-else as its first statement, and nothing reaches
        // it another way.
        let src = include_str!("morse_if.rs");
        let code = src.split("#[cfg(test)]").next().unwrap();
        let mut checked = 0;
        for f in code.split("extern \"C\" fn ").skip(1) {
            let name = f.split('(').next().unwrap();
            if name.starts_with("sbx_morse_work_") {
                continue; // lending itself
            }
            let body = &f[f.find("{\n").unwrap() + 2..];
            let body = &body[..body.find("\n}\n").unwrap()];
            let uses = body
                .match_indices("st()")
                .filter(|&(i, _)| !body[..i].ends_with(|c: char| c.is_alphanumeric() || c == '_'))
                .count();
            if uses > 0 {
                assert_eq!(uses, 1, "{name}: the state asked for more than once");
                assert!(
                    body.trim_start().starts_with("let Some(g) = st() else"),
                    "{name}: the state used without the check first"
                );
                checked += 1;
            }
            assert!(
                !body.contains("WORK.load"),
                "{name}: the area reached around st()"
            );
        }
        assert!(checked >= 75, "only {checked} functions checked");
    }
}
