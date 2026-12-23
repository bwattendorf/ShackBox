//! C interface for Emergency mode's logic (see
//! `include/shackbox_emergency.h`).
//!
//! Five parts, each with its own state: the activation key and confirm
//! screen, the net list, the net log (64 entries in RAM; the ARM side
//! appends each record to the card as it is made), the battery estimate,
//! and the ICS-213 form renderer.
//!
//! **Nothing here transmits and no call here changes a transmit setting.**
//! Entering the mode hands back what to change on screen and in power use
//! (`struct sbx_emg_effects`), nothing else.
//!
//! Integers and pointers only (no float or double by value). One task.
//!
//! The net list, the net log and the form renderer's scratch (about 12.6 kB
//! together) can live in memory the caller gives instead of statics (see
//! `work`): `sbx_emg_work_size`, `sbx_emg_work_init`, then the `*_in`
//! functions, then `sbx_emg_work_done`. A program that uses only those links
//! none of the three statics.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, c_void, CStr};
use core::mem::MaybeUninit;
use emergency::activate::{
    Change, ConfigError, ConfirmConfig, ConfirmError, Effects, Emergency, PressConfig, State,
};
use emergency::battery::{scale_minutes, BatteryConfig, Estimate, Estimator};
use emergency::checkin::{self, Entry, Kind, LogError, NetLog, TimeSource};
use emergency::ics213::{Block, Ics213, Person, Problem, RenderError, RenderOpts};
use emergency::netlist::{ErrorKind, Mode, NetList};
use emergency::text::{Body, Text};

use crate::work;

/// Nets kept from the card file.
pub const MAX_NETS: usize = 32;
/// Log entries kept in RAM.
pub const LOG_CAPACITY: usize = 64;

/// One piece of state (one task only).
struct Global<T>(UnsafeCell<T>);
// SAFETY: one task, no re-entry (see the module comment).
unsafe impl<T> Sync for Global<T> {}

static ACT: Global<Emergency> = Global(UnsafeCell::new(Emergency::DEFAULT));
static NETS: Global<NetList<MAX_NETS>> = Global(UnsafeCell::new(NetList::new()));
static LOG: Global<LogState> = Global(UnsafeCell::new(LogState {
    log: NetLog::new(),
    my_call: [0; 13],
    my_call_len: 0,
}));
static BATT: Global<Estimator> = Global(UnsafeCell::new(Estimator::new(BatteryConfig::DEFAULT)));
static FORM: Global<Ics213> = Global(UnsafeCell::new(Ics213::EMPTY));

struct LogState {
    log: NetLog<LOG_CAPACITY>,
    my_call: [u8; 13],
    my_call_len: usize,
}

fn act() -> &'static mut Emergency {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ACT.0.get() }
}

fn nets() -> &'static mut NetList<MAX_NETS> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *NETS.0.get() }
}

fn log() -> &'static mut LogState {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *LOG.0.get() }
}

fn batt() -> &'static mut Estimator {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *BATT.0.get() }
}

fn form() -> &'static mut Ics213 {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *FORM.0.get() }
}

unsafe fn cstr<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        &[]
    } else {
        // SAFETY: the caller passes a NUL-terminated string or null.
        unsafe { CStr::from_ptr(p) }.to_bytes()
    }
}

/// Copy `n` bytes already in `src` to `buf` and NUL-terminate; the length
/// or -2 when `cap` is too small.
unsafe fn give(src: &[u8], buf: *mut c_char, cap: u32) -> c_int {
    if buf.is_null() || src.len() >= cap as usize {
        return -2;
    }
    // SAFETY: buf holds cap bytes (caller), and src.len() < cap.
    unsafe {
        core::ptr::copy_nonoverlapping(src.as_ptr(), buf as *mut u8, src.len());
        *buf.add(src.len()) = 0;
    }
    src.len() as c_int
}

// ---------------------------------------------------------------- activation

/// Settings (C: `struct sbx_emg_config`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxEmgConfig {
    pub presses: u8,
    pub reserved: [u8; 3],
    pub window_ms: u32,
    pub max_press_ms: u32,
    pub max_gap_ms: u32,
    pub debounce_ms: u32,
    pub confirm_timeout_ms: u32,
    pub confirm_arm_ms: u32,
}

/// What to change on entering (C: `struct sbx_emg_effects`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxEmgEffects {
    pub dim_screen: u8,
    pub power_save: u8,
    pub load_net_list: u8,
    pub open_log: u8,
    pub show_battery: u8,
    pub reserved: [u8; 3],
}

/// Set up (or reset) the activation logic. `cfg` null: the defaults (5
/// presses in 3 s, a press at most 400 ms, gaps at most 800 ms, 15 ms
/// bounce, confirm times out after 10 s and is ignored in its first 1 s).
/// Returns 0, -1 (presses not 4 or 5) or -2 (times refused); on an error
/// the previous settings stay.
///
/// # Safety
/// `cfg` is null or points at a `struct sbx_emg_config`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_init(cfg: *const SbxEmgConfig) -> c_int {
    let (p, c) = if cfg.is_null() {
        (PressConfig::default(), ConfirmConfig::default())
    } else {
        // SAFETY: checked non-null; the caller's struct.
        let k = unsafe { *cfg };
        (
            PressConfig {
                presses: k.presses,
                window_ms: k.window_ms,
                max_press_ms: k.max_press_ms,
                max_gap_ms: k.max_gap_ms,
                debounce_ms: k.debounce_ms,
            },
            ConfirmConfig {
                timeout_ms: k.confirm_timeout_ms,
                arm_ms: k.confirm_arm_ms,
            },
        )
    };
    match Emergency::new(p, c) {
        Ok(e) => {
            *act() = e;
            0
        }
        Err(ConfigError::Presses) => -1,
        Err(ConfigError::Times) => -2,
    }
}

/// An edge of the activation key (`down` 1 pressed, 0 released) at
/// `t_ms`. Returns 1: show the confirm screen; 0: nothing.
#[no_mangle]
pub extern "C" fn sbx_emg_key(t_ms: u32, down: c_int) -> c_int {
    c_int::from(act().key(t_ms, down != 0) == Some(Change::ShowConfirm))
}

/// Call every 100 ms or so. Returns 1 when an unanswered confirm screen
/// timed out (close it; mode stays normal), else 0.
#[no_mangle]
pub extern "C" fn sbx_emg_tick(t_ms: u32) -> c_int {
    c_int::from(act().tick(t_ms) == Some(Change::TimedOut))
}

/// The operator pressed Confirm. 0: emergency mode entered, `out` (may be
/// null) says what to change; -1 no screen up; -2 too soon (still
/// asking); -3 timed out (back to normal).
///
/// # Safety
/// `out` is null or points at a `struct sbx_emg_effects`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_confirm(t_ms: u32, out: *mut SbxEmgEffects) -> c_int {
    match act().confirm(t_ms) {
        Ok(Effects {
            dim_screen,
            power_save,
            load_net_list,
            open_log,
            show_battery,
        }) => {
            if !out.is_null() {
                // SAFETY: checked non-null; the caller's struct.
                unsafe {
                    *out = SbxEmgEffects {
                        dim_screen: dim_screen.into(),
                        power_save: power_save.into(),
                        load_net_list: load_net_list.into(),
                        open_log: open_log.into(),
                        show_battery: show_battery.into(),
                        reserved: [0; 3],
                    };
                }
            }
            0
        }
        Err(ConfirmError::NotAsking) => -1,
        Err(ConfirmError::TooSoon) => -2,
        Err(ConfirmError::TimedOut) => -3,
    }
}

/// Cancel (or any key but Confirm) on the screen. 1 if a screen was
/// closed.
#[no_mangle]
pub extern "C" fn sbx_emg_cancel() -> c_int {
    c_int::from(act().cancel())
}

/// Leave emergency mode. 1 if it was active (restore the operator's
/// screen and power settings).
#[no_mangle]
pub extern "C" fn sbx_emg_leave() -> c_int {
    c_int::from(act().leave())
}

/// 0 normal, 1 confirm screen up, 2 emergency mode.
#[no_mangle]
pub extern "C" fn sbx_emg_state() -> c_int {
    match act().state() {
        State::Normal => 0,
        State::Asking => 1,
        State::Active => 2,
    }
}

// ---------------------------------------------------------------- net list

/// A load error (C: `struct sbx_emg_error`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxEmgError {
    /// Net list: 1-based line. ICS-213: 0.
    pub line: u32,
    /// Net list: 1-based field (0: the whole line). ICS-213: the block.
    pub field: u8,
    /// The kind (see the header).
    pub kind: u8,
    pub reserved: u16,
}

/// A net (C: `struct sbx_emg_net`).
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SbxEmgNet {
    pub freq_hz: u32,
    pub offset_hz: i32,
    pub tone_dhz: u16,
    pub mode: u8,
    pub reserved: u8,
    pub name: [u8; 18],
    pub schedule: [u8; 34],
}

fn net_kind(k: ErrorKind) -> u8 {
    match k {
        ErrorKind::NoHeader => 1,
        ErrorKind::BadHeader => 2,
        ErrorKind::LineTooLong => 3,
        ErrorKind::FieldCount => 4,
        ErrorKind::Quote => 5,
        ErrorKind::NotPrintable => 6,
        ErrorKind::BadName => 7,
        ErrorKind::DuplicateName => 8,
        ErrorKind::BadFrequency => 9,
        ErrorKind::BadMode => 10,
        ErrorKind::BadTone => 11,
        ErrorKind::ToneNotAllowed => 12,
        ErrorKind::BadOffset => 13,
        ErrorKind::OffsetNotAllowed => 14,
        ErrorKind::BadSchedule => 15,
        ErrorKind::TooManyNets => 16,
    }
}

/// Load the net list file's bytes. Returns the number of nets, or -1 with
/// `err` (may be null) naming the first problem; after an error the list
/// is empty.
///
/// # Safety
/// `data` holds `len` bytes (or `len` is 0); `err` is null or points at a
/// `struct sbx_emg_error`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_nets_load(
    data: *const u8,
    len: u32,
    err: *mut SbxEmgError,
) -> c_int {
    // SAFETY: the caller's promises, passed on.
    unsafe { nets_load(nets(), data, len, err) }
}

/// # Safety
/// As `sbx_emg_nets_load`.
unsafe fn nets_load(
    list: &mut NetList<MAX_NETS>,
    data: *const u8,
    len: u32,
    err: *mut SbxEmgError,
) -> c_int {
    let bytes: &[u8] = if data.is_null() || len == 0 {
        &[]
    } else {
        // SAFETY: the caller's buffer of len bytes.
        unsafe { core::slice::from_raw_parts(data, len as usize) }
    };
    match list.load(bytes) {
        Ok(n) => n as c_int,
        Err(e) => {
            if !err.is_null() {
                // SAFETY: checked non-null; the caller's struct.
                unsafe {
                    *err = SbxEmgError {
                        line: e.line,
                        field: e.field,
                        kind: net_kind(e.kind),
                        reserved: 0,
                    };
                }
            }
            -1
        }
    }
}

#[no_mangle]
pub extern "C" fn sbx_emg_nets_count() -> c_int {
    nets().len() as c_int
}

fn padded<const M: usize>(s: &[u8]) -> [u8; M] {
    let mut f = [0u8; M];
    for (d, &c) in f.iter_mut().zip(s.iter().take(M - 1)) {
        *d = c;
    }
    f
}

/// Net `i` into `out`. 0, or -1 if there is no such net.
///
/// # Safety
/// `out` points at a `struct sbx_emg_net`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_net_get(i: u32, out: *mut SbxEmgNet) -> c_int {
    // SAFETY: the caller's promise, passed on.
    unsafe { net_get(nets(), i, out) }
}

/// # Safety
/// As `sbx_emg_net_get`.
unsafe fn net_get(list: &NetList<MAX_NETS>, i: u32, out: *mut SbxEmgNet) -> c_int {
    let Some(n) = list.get(i as usize) else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    // SAFETY: checked non-null; the caller's struct.
    unsafe {
        *out = SbxEmgNet {
            freq_hz: n.freq_hz,
            offset_hz: n.offset_hz,
            tone_dhz: n.tone_dhz,
            mode: n.mode.code(),
            reserved: 0,
            name: padded(n.name.as_bytes()),
            schedule: padded(n.schedule.as_bytes()),
        };
    }
    0
}

/// The name of mode code `code` ("FM", "USB", "DV" ...), NUL-terminated;
/// "" for an unknown code.
#[no_mangle]
pub extern "C" fn sbx_emg_mode_name(code: u8) -> *const c_char {
    let s: &'static [u8] = match Mode::ALL.get(code as usize) {
        Some(Mode::Fm) => b"FM\0",
        Some(Mode::Nfm) => b"NFM\0",
        Some(Mode::Am) => b"AM\0",
        Some(Mode::Usb) => b"USB\0",
        Some(Mode::Lsb) => b"LSB\0",
        Some(Mode::Cw) => b"CW\0",
        Some(Mode::Rtty) => b"RTTY\0",
        Some(Mode::Dv) => b"DV\0",
        Some(Mode::Dmr) => b"DMR\0",
        Some(Mode::Ysf) => b"YSF\0",
        Some(Mode::P25) => b"P25\0",
        Some(Mode::Nxdn) => b"NXDN\0",
        Some(Mode::M17) => b"M17\0",
        Some(Mode::Pkt) => b"PKT\0",
        None => b"\0",
    };
    s.as_ptr() as *const c_char
}

// ---------------------------------------------------------------- net log

/// A log entry to add (C: `struct sbx_emg_entry`).
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct SbxEmgEntry {
    pub date: u32,
    pub time: u32,
    pub freq_hz: u32,
    /// 0 GPS, 1 the radio's clock.
    pub source: u8,
    /// Mode code, as in `sbx_emg_mode_name`.
    pub mode: u8,
    /// 0 check-in, 1 check-out, 2 routine, 3 welfare, 4 priority,
    /// 5 emergency, 6 note.
    pub kind: u8,
    pub reserved: u8,
    pub station: *const c_char,
    pub net: *const c_char,
    pub text: *const c_char,
}

/// Our call, for STATION_CALLSIGN. Up to 13 characters.
///
/// # Safety
/// `call` is NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_log_set_call(call: *const c_char) {
    // SAFETY: the caller's promise, passed on.
    unsafe { log_set_call(log(), call) }
}

/// # Safety
/// As `sbx_emg_log_set_call`.
unsafe fn log_set_call(l: &mut LogState, call: *const c_char) {
    let c = unsafe { cstr(call) };
    let n = c.len().min(l.my_call.len());
    l.my_call[..n].copy_from_slice(&c[..n]);
    l.my_call[..n].make_ascii_uppercase();
    l.my_call_len = n;
}

/// Add an entry. Returns its number (1-based), or -1 bad date, -2 bad
/// time, -3 bad call, -4 log full (save and clear), -5 a text too long or
/// not printable (net 16, text 64), -6 a bad code.
///
/// # Safety
/// `e` points at a `struct sbx_emg_entry` whose strings are NUL-terminated
/// or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_log_add(e: *const SbxEmgEntry) -> c_int {
    // SAFETY: the caller's promise, passed on.
    unsafe { log_add(log(), e) }
}

/// # Safety
/// As `sbx_emg_log_add`.
unsafe fn log_add(l: &mut LogState, e: *const SbxEmgEntry) -> c_int {
    if e.is_null() {
        return -6;
    }
    // SAFETY: checked non-null; the caller's struct.
    let c = unsafe { *e };
    let mut x = Entry::new();
    x.date = c.date;
    x.time = c.time;
    x.freq_hz = c.freq_hz;
    x.source = match c.source {
        0 => TimeSource::Gps,
        1 => TimeSource::Clock,
        _ => return -6,
    };
    x.mode = match Mode::ALL.get(c.mode as usize) {
        Some(m) => *m,
        None => return -6,
    };
    x.kind = match Kind::from_code(c.kind) {
        Some(k) => k,
        None => return -6,
    };
    x.station.set_upper(unsafe { cstr(c.station) });
    if x.net.try_set(unsafe { cstr(c.net) }).is_err()
        || x.text.try_set(unsafe { cstr(c.text) }).is_err()
    {
        return -5;
    }
    match l.log.add(x) {
        Ok(n) => n as c_int,
        Err(LogError::BadDate) => -1,
        Err(LogError::BadTime) => -2,
        Err(LogError::BadCall) => -3,
        Err(LogError::Full) => -4,
    }
}

#[no_mangle]
pub extern "C" fn sbx_emg_log_count() -> c_int {
    log().log.len() as c_int
}

/// Forget every entry (the card file is not touched).
#[no_mangle]
pub extern "C" fn sbx_emg_log_clear() {
    log().log.clear();
}

/// The ADIF file header into `buf`, NUL-terminated. The length, or -2 if
/// `cap` is too small.
///
/// # Safety
/// `buf` holds `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_log_adif_header(buf: *mut c_char, cap: u32) -> c_int {
    let mut tmp = [0u8; 128];
    match checkin::write_adif_header(&mut tmp) {
        Some(n) => unsafe { give(&tmp[..n], buf, cap) },
        None => -2,
    }
}

/// Entry `i` (0-based) as one ADIF record, NUL-terminated. The length,
/// -1 no such entry, -2 `cap` too small.
///
/// # Safety
/// `buf` holds `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_log_adif(i: u32, buf: *mut c_char, cap: u32) -> c_int {
    // SAFETY: the caller's promise, passed on.
    unsafe { log_adif(log(), i, buf, cap) }
}

/// # Safety
/// As `sbx_emg_log_adif`.
unsafe fn log_adif(l: &LogState, i: u32, buf: *mut c_char, cap: u32) -> c_int {
    let Some(e) = l.log.get(i as usize) else {
        return -1;
    };
    let mut tmp = [0u8; 512];
    match checkin::write_adif(e, &l.my_call[..l.my_call_len], &mut tmp) {
        Some(n) => unsafe { give(&tmp[..n], buf, cap) },
        None => -2,
    }
}

/// Entry `i` (0-based) as one text line (with its newline),
/// NUL-terminated. The length, -1 no such entry, -2 `cap` too small.
///
/// # Safety
/// `buf` holds `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_log_text(i: u32, buf: *mut c_char, cap: u32) -> c_int {
    // SAFETY: the caller's promise, passed on.
    unsafe { log_text(log(), i, buf, cap) }
}

/// # Safety
/// As `sbx_emg_log_text`.
unsafe fn log_text(l: &LogState, i: u32, buf: *mut c_char, cap: u32) -> c_int {
    let Some(e) = l.log.get(i as usize) else {
        return -1;
    };
    let mut tmp = [0u8; 256];
    match checkin::write_text(e, i + 1, &mut tmp) {
        Some(n) => unsafe { give(&tmp[..n], buf, cap) },
        None => -2,
    }
}

// ---------------------------------------------------------------- battery

/// Start the estimate over (a new battery, or the radio started).
#[no_mangle]
pub extern "C" fn sbx_emg_batt_reset() {
    batt().reset();
}

/// A level sample: `t_s` seconds from any fixed start, level 0..1000 per
/// mille (from the radio's battery reading or the operator's own voltage
/// table).
#[no_mangle]
pub extern "C" fn sbx_emg_batt_sample(t_s: u32, permille: u16) {
    batt().sample(t_s, permille);
}

/// The estimate: 0 unknown (not enough data yet), 1 charging, 2 at least
/// `*minutes`, 3 about `*minutes` left. `minutes` may be null.
///
/// # Safety
/// `minutes` is null or points at a `uint32_t`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_batt_estimate(minutes: *mut u32) -> c_int {
    let (code, m) = match batt().estimate() {
        Estimate::Unknown => (0, 0),
        Estimate::Charging => (1, 0),
        Estimate::AtLeast(m) => (2, m),
        Estimate::Minutes(m) => (3, m),
    };
    if !minutes.is_null() {
        // SAFETY: checked non-null.
        unsafe { *minutes = m };
    }
    code
}

/// Minutes left after the draw changes from `draw_now_ma` to `draw_new_ma`
/// (both measured by the operator). 0 and `*out` set, or -1 if a draw is
/// 0.
///
/// # Safety
/// `out` points at a `uint32_t`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_batt_scale(
    minutes: u32,
    draw_now_ma: u32,
    draw_new_ma: u32,
    out: *mut u32,
) -> c_int {
    match (
        scale_minutes(minutes, draw_now_ma, draw_new_ma),
        out.is_null(),
    ) {
        (Some(m), false) => {
            // SAFETY: checked non-null.
            unsafe { *out = m };
            0
        }
        _ => -1,
    }
}

// ---------------------------------------------------------------- ICS-213

/// The form (C: `struct sbx_emg_ics213`). Strings NUL-terminated or null
/// (empty).
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct SbxEmgIcs213 {
    pub incident: *const c_char,
    pub to_name: *const c_char,
    pub to_position: *const c_char,
    pub from_name: *const c_char,
    pub from_position: *const c_char,
    pub subject: *const c_char,
    pub message: *const c_char,
    pub approved_name: *const c_char,
    pub approved_position: *const c_char,
    pub reply: *const c_char,
    pub replied_name: *const c_char,
    pub replied_position: *const c_char,
    pub date: u32,
    pub reply_date: u32,
    pub time: u16,
    pub reply_time: u16,
}

unsafe fn put<const N: usize>(t: &mut Text<N>, p: *const c_char, block: Block) -> Result<(), u8> {
    t.try_set(unsafe { cstr(p) }).map_err(|_| block as u8)
}

unsafe fn put_body<const N: usize>(
    t: &mut Body<N>,
    p: *const c_char,
    block: Block,
) -> Result<(), u8> {
    t.try_set(unsafe { cstr(p) }).map_err(|_| block as u8)
}

unsafe fn put_person(
    p: &mut Person,
    name: *const c_char,
    pos: *const c_char,
    block: Block,
) -> Result<(), u8> {
    unsafe {
        put(&mut p.name, name, block)?;
        put(&mut p.position, pos, block)
    }
}

unsafe fn fill(f: &mut Ics213, c: &SbxEmgIcs213) -> Result<(), u8> {
    *f = Ics213::EMPTY;
    unsafe {
        put(&mut f.incident, c.incident, Block::Incident)?;
        put_person(&mut f.to, c.to_name, c.to_position, Block::To)?;
        put_person(&mut f.from, c.from_name, c.from_position, Block::From)?;
        put(&mut f.subject, c.subject, Block::Subject)?;
        put_body(&mut f.message, c.message, Block::Message)?;
        put_person(
            &mut f.approved_by,
            c.approved_name,
            c.approved_position,
            Block::ApprovedBy,
        )?;
        put_body(&mut f.reply, c.reply, Block::Reply)?;
        put_person(
            &mut f.replied_by,
            c.replied_name,
            c.replied_position,
            Block::RepliedBy,
        )?;
    }
    f.date = c.date;
    f.time = c.time;
    f.reply_date = c.reply_date;
    f.reply_time = c.reply_time;
    Ok(())
}

/// Render the form as plain text (lines at most `width`, 40..120; CR LF
/// line ends if `crlf`), NUL-terminated. The length, or -1 form error
/// (`err`, may be null: `field` = block 1..10, `kind` 1 missing, 2 not a
/// real date/time, 3 reply and replied-by do not match, 4 text too long or
/// not printable), -2 bad width, -3 `cap` too small. Sends nothing.
///
/// # Safety
/// `f` points at a `struct sbx_emg_ics213` (strings NUL-terminated or
/// null); `buf` holds `cap` bytes; `err` is null or a `struct
/// sbx_emg_error`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_ics213_render(
    f: *const SbxEmgIcs213,
    width: u8,
    crlf: c_int,
    buf: *mut c_char,
    cap: u32,
    err: *mut SbxEmgError,
) -> c_int {
    // SAFETY: the caller's promises, passed on.
    unsafe { ics213_render(form(), f, width, crlf, buf, cap, err) }
}

/// Render with `form` as the scratch (filled from `f` first).
///
/// # Safety
/// As `sbx_emg_ics213_render`.
unsafe fn ics213_render(
    form: &mut Ics213,
    f: *const SbxEmgIcs213,
    width: u8,
    crlf: c_int,
    buf: *mut c_char,
    cap: u32,
    err: *mut SbxEmgError,
) -> c_int {
    let set_err = |block: u8, kind: u8| {
        if !err.is_null() {
            // SAFETY: checked non-null; the caller's struct.
            unsafe {
                *err = SbxEmgError {
                    line: 0,
                    field: block,
                    kind,
                    reserved: 0,
                };
            }
        }
    };
    if f.is_null() || buf.is_null() {
        return -3;
    }
    // SAFETY: checked non-null; the caller's struct.
    if let Err(block) = unsafe { fill(form, &*f) } {
        set_err(block, 4);
        return -1;
    }
    // SAFETY: the caller's buffer of cap bytes; one byte kept for the NUL.
    let out = unsafe { core::slice::from_raw_parts_mut(buf as *mut u8, cap as usize) };
    let Some((_, room)) = out.split_last_mut() else {
        return -3;
    };
    let opts = RenderOpts {
        width,
        crlf: crlf != 0,
    };
    match form.render(opts, room) {
        Ok(n) => {
            if let Some(b) = out.get_mut(n) {
                *b = 0;
            }
            n as c_int
        }
        Err(RenderError::Form(e)) => {
            let kind = match e.problem {
                Problem::Missing => 1,
                Problem::Invalid => 2,
                Problem::ReplyMismatch => 3,
            };
            set_err(e.block as u8, kind);
            -1
        }
        Err(RenderError::Width) => -2,
        Err(RenderError::NoRoom) => -3,
    }
}

// ------------------------------------------------- in caller memory

/// What every `*_in` function returns for a `work` not made by
/// `sbx_emg_work_init` (or after `sbx_emg_work_done`).
pub const SBX_EMG_BAD_WORK: c_int = -9;

/// The net list, the net log and the form scratch, in the caller's memory.
struct Work {
    nets: NetList<MAX_NETS>,
    log: LogState,
    form: Ics213,
}

const TAG: u32 = 0x454d_4731; // "EMG1"

/// # Safety
/// `w` is null or an area given to `sbx_emg_work_init`; one task.
unsafe fn work_of<'a>(w: *mut c_void) -> Option<&'a mut Work> {
    // SAFETY: as the caller promises.
    unsafe { work::get::<Work>(w, TAG) }
}

/// Bytes of memory `sbx_emg_work_init` needs (about 12.6 kB on the ARM).
#[no_mangle]
pub extern "C" fn sbx_emg_work_size() -> u32 {
    work::size::<Work>()
}

/// Make an empty net list and net log (no call set) in `mem` (`len` bytes,
/// any alignment; the caller's until `sbx_emg_work_done`). 0, -1 `mem` is
/// null, -2 `len` is under `sbx_emg_work_size()` (nothing written).
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; every field written in place (not built
    // on the stack).
    unsafe {
        work::place::<Work>(mem, len, TAG, |p| {
            core::ptr::addr_of_mut!((*p).nets).write(NetList::new());
            let l = core::ptr::addr_of_mut!((*p).log);
            NetLog::init_in(
                &mut *core::ptr::addr_of_mut!((*l).log).cast::<MaybeUninit<NetLog<LOG_CAPACITY>>>(),
            );
            core::ptr::addr_of_mut!((*l).my_call).write([0; 13]);
            core::ptr::addr_of_mut!((*l).my_call_len).write(0);
            core::ptr::addr_of_mut!((*p).form).write(Ics213::EMPTY);
        })
    }
}

/// Mark `work` unused (later calls with it are refused); the caller may then
/// free it.
///
/// # Safety
/// `work` is null or an area given to `sbx_emg_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<Work>(work, TAG) }
}

/// As `sbx_emg_nets_load`, into `work`'s list; `SBX_EMG_BAD_WORK` for a bad
/// `work`.
///
/// # Safety
/// `work` is null or an area given to `sbx_emg_work_init`; the rest as
/// `sbx_emg_nets_load`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_nets_load_in(
    work: *mut c_void,
    data: *const u8,
    len: u32,
    err: *mut SbxEmgError,
) -> c_int {
    // SAFETY: the caller's promises.
    match unsafe { work_of(work) } {
        Some(w) => unsafe { nets_load(&mut w.nets, data, len, err) },
        None => SBX_EMG_BAD_WORK,
    }
}

/// As `sbx_emg_nets_count`, for `work`'s list.
///
/// # Safety
/// `work` is null or an area given to `sbx_emg_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_nets_count_in(work: *mut c_void) -> c_int {
    // SAFETY: the caller's promise.
    match unsafe { work_of(work) } {
        Some(w) => w.nets.len() as c_int,
        None => SBX_EMG_BAD_WORK,
    }
}

/// As `sbx_emg_net_get`, from `work`'s list.
///
/// # Safety
/// `work` is null or an area given to `sbx_emg_work_init`; `out` as
/// `sbx_emg_net_get`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_net_get_in(
    work: *mut c_void,
    i: u32,
    out: *mut SbxEmgNet,
) -> c_int {
    // SAFETY: the caller's promises.
    match unsafe { work_of(work) } {
        Some(w) => unsafe { net_get(&w.nets, i, out) },
        None => SBX_EMG_BAD_WORK,
    }
}

/// As `sbx_emg_log_set_call`, for `work`'s log.
///
/// # Safety
/// `work` is null or an area given to `sbx_emg_work_init`; `call` as
/// `sbx_emg_log_set_call`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_log_set_call_in(work: *mut c_void, call: *const c_char) {
    // SAFETY: the caller's promises.
    if let Some(w) = unsafe { work_of(work) } {
        unsafe { log_set_call(&mut w.log, call) }
    }
}

/// As `sbx_emg_log_add`, to `work`'s log (`LOG_CAPACITY` entries).
///
/// # Safety
/// `work` is null or an area given to `sbx_emg_work_init`; `e` as
/// `sbx_emg_log_add`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_log_add_in(work: *mut c_void, e: *const SbxEmgEntry) -> c_int {
    // SAFETY: the caller's promises.
    match unsafe { work_of(work) } {
        Some(w) => unsafe { log_add(&mut w.log, e) },
        None => SBX_EMG_BAD_WORK,
    }
}

/// As `sbx_emg_log_count`, for `work`'s log.
///
/// # Safety
/// `work` is null or an area given to `sbx_emg_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_log_count_in(work: *mut c_void) -> c_int {
    // SAFETY: the caller's promise.
    match unsafe { work_of(work) } {
        Some(w) => w.log.log.len() as c_int,
        None => SBX_EMG_BAD_WORK,
    }
}

/// As `sbx_emg_log_clear`, for `work`'s log.
///
/// # Safety
/// `work` is null or an area given to `sbx_emg_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_log_clear_in(work: *mut c_void) {
    // SAFETY: the caller's promise.
    if let Some(w) = unsafe { work_of(work) } {
        w.log.log.clear();
    }
}

/// As `sbx_emg_log_adif`, from `work`'s log.
///
/// # Safety
/// `work` is null or an area given to `sbx_emg_work_init`; `buf` holds
/// `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_log_adif_in(
    work: *mut c_void,
    i: u32,
    buf: *mut c_char,
    cap: u32,
) -> c_int {
    // SAFETY: the caller's promises.
    match unsafe { work_of(work) } {
        Some(w) => unsafe { log_adif(&w.log, i, buf, cap) },
        None => SBX_EMG_BAD_WORK,
    }
}

/// As `sbx_emg_log_text`, from `work`'s log.
///
/// # Safety
/// `work` is null or an area given to `sbx_emg_work_init`; `buf` holds
/// `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_log_text_in(
    work: *mut c_void,
    i: u32,
    buf: *mut c_char,
    cap: u32,
) -> c_int {
    // SAFETY: the caller's promises.
    match unsafe { work_of(work) } {
        Some(w) => unsafe { log_text(&w.log, i, buf, cap) },
        None => SBX_EMG_BAD_WORK,
    }
}

/// As `sbx_emg_ics213_render`, with `work`'s scratch.
///
/// # Safety
/// `work` is null or an area given to `sbx_emg_work_init`; the rest as
/// `sbx_emg_ics213_render`.
#[no_mangle]
pub unsafe extern "C" fn sbx_emg_ics213_render_in(
    work: *mut c_void,
    f: *const SbxEmgIcs213,
    width: u8,
    crlf: c_int,
    buf: *mut c_char,
    cap: u32,
    err: *mut SbxEmgError,
) -> c_int {
    // SAFETY: the caller's promises.
    match unsafe { work_of(work) } {
        Some(w) => unsafe { ics213_render(&mut w.form, f, width, crlf, buf, cap, err) },
        None => SBX_EMG_BAD_WORK,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use core::mem::{offset_of, size_of};

    #[test]
    fn layout_matches_the_header() {
        assert_eq!(size_of::<SbxEmgConfig>(), 28);
        assert_eq!(size_of::<SbxEmgEffects>(), 8);
        assert_eq!(size_of::<SbxEmgError>(), 8);
        assert_eq!(size_of::<SbxEmgNet>(), 64);
        assert_eq!(offset_of!(SbxEmgNet, name), 12);
        assert_eq!(offset_of!(SbxEmgNet, schedule), 30);
        assert_eq!(offset_of!(SbxEmgEntry, station), 16);
    }

    /// The whole C surface: no function name talks about transmit, PTT
    /// or power settings, and the effects struct has no such field.
    #[test]
    fn no_transmit_control_in_the_c_interface() {
        let bad = ["tx", "transmit", "ptt", "rf_power", "power_limit", "key_up"];
        let src = include_str!("emergency_if.rs");
        let hdr = include_str!("../include/shackbox_emergency.h");
        let mut names = 0;
        for line in src.lines().filter(|l| l.contains("extern \"C\" fn ")) {
            let name = line
                .split("fn ")
                .nth(1)
                .unwrap_or("")
                .split('(')
                .next()
                .unwrap_or("")
                .to_ascii_lowercase();
            assert!(name.starts_with("sbx_emg_"), "{name}");
            for b in bad {
                assert!(!name.contains(b), "{name} mentions {b}");
            }
            assert!(hdr.contains(&name), "{name} not in the header");
            names += 1;
        }
        assert!(names >= 20, "found {names} functions");
        // Header prototypes and struct fields.
        for line in hdr.lines() {
            let t = line.trim_start();
            if t.starts_with('*') || t.starts_with("/*") {
                continue;
            }
            let code = line.split("/*").next().unwrap_or("").to_ascii_lowercase();
            for b in bad {
                assert!(!code.contains(b), "header code mentions {b}: {line}");
            }
        }
    }

    fn s(b: &[u8]) -> *const c_char {
        b.as_ptr().cast()
    }

    /// The net list, the log and the form in a caller's area: refused
    /// cleanly when too small or not made, and giving exactly what the
    /// static state gives (the only test here that uses the statics).
    #[test]
    fn the_work_area_does_what_the_statics_do() {
        let size = sbx_emg_work_size();
        let mut mem = vec![0u8; size as usize + 1];
        let m = mem[1..].as_mut_ptr().cast::<c_void>();
        let entry = |station: &'static [u8], kind: u8, text: *const c_char| SbxEmgEntry {
            date: 20261217,
            time: 155300,
            freq_hz: 146_940_000,
            source: 0,
            mode: 0,
            kind,
            reserved: 0,
            station: s(station),
            net: s(b"TEST VHF\0"),
            text,
        };
        let nets = b"name,freq_hz,mode,tone,offset_hz,schedule\nTEST VHF,146940000,FM,100.0,-600000,Sun 2000 local\nTEST HF,3940000,LSB,,,\n";
        let mut err = SbxEmgError::default();
        let mut buf = [0 as c_char; 1024];
        let mut buf2 = [0 as c_char; 1024];
        // SAFETY (all below): the test's own memory, buffers and strings.
        unsafe {
            assert_eq!(
                sbx_emg_work_init(core::ptr::null_mut(), size),
                work::WORK_NULL
            );
            assert_eq!(
                sbx_emg_work_init(m, size - 1),
                work::WORK_SMALL,
                "one byte short"
            );
            // Not made: every call refused, nothing written.
            assert_eq!(
                sbx_emg_nets_load_in(m, nets.as_ptr(), nets.len() as u32, &mut err),
                SBX_EMG_BAD_WORK
            );
            assert_eq!(sbx_emg_nets_count_in(m), SBX_EMG_BAD_WORK);
            assert_eq!(
                sbx_emg_log_add_in(m, &entry(b"K1ABC\0", 0, core::ptr::null())),
                SBX_EMG_BAD_WORK
            );
            assert_eq!(sbx_emg_log_count_in(m), SBX_EMG_BAD_WORK);
            assert_eq!(
                sbx_emg_log_text_in(m, 0, buf.as_mut_ptr(), 1024),
                SBX_EMG_BAD_WORK
            );
            assert_eq!(sbx_emg_work_init(m, size), 0);
            assert_eq!((sbx_emg_nets_count_in(m), sbx_emg_log_count_in(m)), (0, 0));

            // Nets.
            assert_eq!(
                sbx_emg_nets_load_in(m, nets.as_ptr(), nets.len() as u32, &mut err),
                2
            );
            assert_eq!(
                sbx_emg_nets_load(nets.as_ptr(), nets.len() as u32, &mut err),
                2
            );
            let (mut a, mut b) = (
                core::mem::zeroed::<SbxEmgNet>(),
                core::mem::zeroed::<SbxEmgNet>(),
            );
            for i in 0..3 {
                assert_eq!(sbx_emg_net_get_in(m, i, &mut a), sbx_emg_net_get(i, &mut b));
                assert_eq!(a, b);
            }
            assert_eq!(a.freq_hz, 3_940_000);
            let bad =
                b"name,freq_hz,mode,tone,offset_hz,schedule\nTEST SSB,7200000,USB,,-600000,\n";
            assert_eq!(
                sbx_emg_nets_load_in(m, bad.as_ptr(), bad.len() as u32, &mut err),
                -1
            );
            assert_eq!((err.line, err.field), (2, 5));
            assert_eq!(sbx_emg_nets_count_in(m), 0);
            assert_eq!(
                sbx_emg_nets_count(),
                2,
                "the static list is a different one"
            );

            // Log.
            sbx_emg_log_clear();
            sbx_emg_log_set_call(s(b"W1BAW\0"));
            sbx_emg_log_set_call_in(m, s(b"W1BAW\0"));
            let e1 = entry(b"k1abc\0", 0, core::ptr::null());
            let e2 = entry(b"N1XYZ\0", 4, s(b"Shelter 2 needs water\0"));
            for e in [&e1, &e2] {
                assert_eq!(sbx_emg_log_add_in(m, e), sbx_emg_log_add(e));
            }
            assert_eq!(sbx_emg_log_count_in(m), 2);
            for i in 0..3 {
                let n = sbx_emg_log_adif_in(m, i, buf.as_mut_ptr(), 1024);
                assert_eq!(n, sbx_emg_log_adif(i, buf2.as_mut_ptr(), 1024));
                assert_eq!(buf[..n.max(0) as usize], buf2[..n.max(0) as usize]);
                let n = sbx_emg_log_text_in(m, i, buf.as_mut_ptr(), 1024);
                assert_eq!(n, sbx_emg_log_text(i, buf2.as_mut_ptr(), 1024));
                assert_eq!(buf[..n.max(0) as usize], buf2[..n.max(0) as usize]);
            }
            // Full at LOG_CAPACITY, as the static one.
            let mut last = 0;
            for _ in 0..LOG_CAPACITY + 5 {
                last = sbx_emg_log_add_in(m, &e1);
            }
            assert_eq!(last, -4);
            assert_eq!(sbx_emg_log_count_in(m), LOG_CAPACITY as c_int);
            sbx_emg_log_clear_in(m);
            assert_eq!(sbx_emg_log_count_in(m), 0);
            assert_eq!(sbx_emg_log_count(), 2, "the static log is a different one");
            sbx_emg_log_clear();

            // Form.
            let form = SbxEmgIcs213 {
                incident: core::ptr::null(),
                to_name: s(b"Jane Example\0"),
                to_position: s(b"EOC Logistics Chief\0"),
                from_name: s(b"W1BAW\0"),
                from_position: core::ptr::null(),
                subject: s(b"Supplies needed at Shelter 2\0"),
                message: s(b"Need 40 cots and 200 bottles of water by 2000 local.\0"),
                approved_name: core::ptr::null(),
                approved_position: core::ptr::null(),
                reply: core::ptr::null(),
                replied_name: core::ptr::null(),
                replied_position: core::ptr::null(),
                date: 20261217,
                reply_date: 0,
                time: 1553,
                reply_time: 0,
            };
            let n = sbx_emg_ics213_render_in(m, &form, 40, 1, buf.as_mut_ptr(), 1024, &mut err);
            assert!(n > 0);
            assert_eq!(
                n,
                sbx_emg_ics213_render(&form, 40, 1, buf2.as_mut_ptr(), 1024, &mut err)
            );
            assert_eq!(buf[..n as usize], buf2[..n as usize]);
            assert_eq!(
                sbx_emg_ics213_render_in(m, &form, 30, 1, buf.as_mut_ptr(), 1024, &mut err),
                -2
            );

            // Done: refused again.
            sbx_emg_work_done(m);
            assert_eq!(sbx_emg_log_count_in(m), SBX_EMG_BAD_WORK);
            assert_eq!(
                sbx_emg_ics213_render_in(m, &form, 40, 1, buf.as_mut_ptr(), 1024, &mut err),
                SBX_EMG_BAD_WORK
            );
        }
    }
}
