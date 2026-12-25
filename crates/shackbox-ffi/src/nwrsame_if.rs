//! C interface for NOAA Weather Radio SAME / EAS receive (see
//! `include/shackbox_nwrsame.h`).
//!
//! FM receive audio (8000, 12000, 16000 or 24000 Hz) is pushed in; each
//! decoded warning header or End Of Message waits in a small queue with its
//! parsed fields and the raw header text until taken. A county filter marks
//! whether an alert covers the receiver's own area. The 1050 Hz attention
//! tone is reported separately. Receive only: nothing here transmits.
//! Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use nwrsame::message::{Header, Location, MAX_LOC, STATION_MAX};
use nwrsame::rx::{Counts, Event, Receiver};

const QUEUE: usize = 4;
/// The longest raw header kept (the voted bytes up to the terminator).
pub const TEXT_MAX: usize = 268;
/// Counties the filter holds.
const MAX_COUNTIES: usize = 16;

/// A decoded message's fields (C: `struct sbx_nwr_msg`).
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SbxNwrMsg {
    /// 1 = a warning header (`ZCZC`), 2 = End Of Message (`NNNN`).
    pub kind: u8,
    /// 1 if the alert covers a set county, or no county filter is set.
    pub for_me: u8,
    /// Number of location codes (0..=31).
    pub loc_count: u8,
    pub reserved: u8,
    /// Originator, NUL-terminated (e.g. `WXR`).
    pub org: [u8; 4],
    /// Event code, NUL-terminated (e.g. `TOR`).
    pub event: [u8; 4],
    /// Station identifier, NUL-terminated (up to 8 characters).
    pub station: [u8; 9],
    pub reserved2: u8,
    pub reserved3: u16,
    /// Valid time period in minutes (from `+TTTT`).
    pub purge_min: u16,
    /// Issue day of year, 1..=366 (`JJJ`).
    pub issue_day: u16,
    pub issue_hour: u8,
    pub issue_min: u8,
    /// Length of the raw header text (without the NUL).
    pub text_len: u16,
    /// Location codes `PSSCCC` as numbers.
    pub locations: [u32; MAX_LOC],
    /// Counts the messages finished since `sbx_nwr_init`.
    pub seq: u32,
}

/// Counts for a status display (C: `struct sbx_nwr_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxNwrCounts {
    pub preambles: u32,
    pub alerts: u32,
    pub eoms: u32,
    pub discarded: u32,
    pub filtered: u32,
    /// Messages overwritten before they were taken.
    pub msgs_lost: u32,
}

const EMPTY: SbxNwrMsg = SbxNwrMsg {
    kind: 0,
    for_me: 0,
    loc_count: 0,
    reserved: 0,
    org: [0; 4],
    event: [0; 4],
    station: [0; 9],
    reserved2: 0,
    reserved3: 0,
    purge_min: 0,
    issue_day: 0,
    issue_hour: 0,
    issue_min: 0,
    text_len: 0,
    locations: [0; MAX_LOC],
    seq: 0,
};

fn field<const N: usize>(s: &[u8]) -> [u8; N] {
    let mut f = [0u8; N];
    for (d, &c) in f.iter_mut().zip(s.iter().take(N - 1)) {
        *d = c;
    }
    f
}

fn fill(m: &mut SbxNwrMsg, h: &Header, for_me: bool) {
    m.kind = 1;
    m.for_me = for_me as u8;
    m.org[..3].copy_from_slice(&h.org);
    m.org[3] = 0;
    m.event[..3].copy_from_slice(&h.event);
    m.event[3] = 0;
    m.station = field::<9>(h.station());
    m.purge_min = h.purge_min;
    m.issue_day = h.issue_day;
    m.issue_hour = h.issue_hour;
    m.issue_min = h.issue_min;
    let n = (h.loc_count as usize).min(MAX_LOC);
    m.loc_count = n as u8;
    for (slot, loc) in m.locations.iter_mut().zip(h.locs()) {
        *slot = loc.0;
    }
    let _ = STATION_MAX;
}

/// The finished messages waiting to be taken, each with its raw text.
struct Queue {
    msgs: [SbxNwrMsg; QUEUE],
    texts: [[u8; TEXT_MAX]; QUEUE],
    head: usize,
    len: usize,
    seq: u32,
    lost: u32,
}

impl Queue {
    fn put(&mut self, mut m: SbxNwrMsg, raw: &[u8]) {
        if self.len == QUEUE {
            self.head = (self.head + 1) % QUEUE;
            self.len -= 1;
            self.lost = self.lost.wrapping_add(1);
        }
        let i = (self.head + self.len) % QUEUE;
        let n = raw.len().min(TEXT_MAX);
        self.seq = self.seq.wrapping_add(1);
        m.text_len = n as u16;
        m.seq = self.seq;
        if let (Some(t), Some(slot)) = (self.texts.get_mut(i), self.msgs.get_mut(i)) {
            t[..n].copy_from_slice(&raw[..n]);
            *slot = m;
            self.len += 1;
        }
    }
}

struct State {
    rx: Option<Receiver>,
    q: Queue,
    counties: [Location; MAX_COUNTIES],
    ncounties: usize,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(State {
    rx: None,
    q: Queue {
        msgs: [EMPTY; QUEUE],
        texts: [[0; TEXT_MAX]; QUEUE],
        head: 0,
        len: 0,
        seq: 0,
        lost: 0,
    },
    counties: [Location(0); MAX_COUNTIES],
    ncounties: 0,
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// Start (or restart) the receiver for `rate_hz` audio (8000, 12000, 16000
/// or 24000). Everything is forgotten; the county filter is kept. Returns
/// 0, or -1 for a rate it does not take.
#[no_mangle]
pub extern "C" fn sbx_nwr_init(rate_hz: c_int) -> c_int {
    if rate_hz <= 0 {
        return -1;
    }
    let Some(mut r) = Receiver::new(rate_hz as u32) else {
        return -1;
    };
    let s = st();
    r.set_counties(&s.counties[..s.ncounties]);
    s.rx = Some(r);
    s.q.head = 0;
    s.q.len = 0;
    s.q.seq = 0;
    s.q.lost = 0;
    0
}

/// Set the receiver's own counties, each `PSSCCC` (or `0SSCCC`). An alert
/// covering any of them is marked `for_me`; an empty list (`n` 0) means no
/// filter, every alert `for_me`. At most 16 are kept. Returns the number
/// kept, or -1 if `codes` is NULL with `n > 0`.
///
/// # Safety
/// `codes` points to `n` `uint32_t` values, or is NULL with `n == 0`.
#[no_mangle]
pub unsafe extern "C" fn sbx_nwr_set_counties(codes: *const u32, n: c_int) -> c_int {
    let s = st();
    if n <= 0 {
        s.ncounties = 0;
    } else {
        if codes.is_null() {
            return -1;
        }
        let n = (n as usize).min(MAX_COUNTIES);
        // SAFETY: the caller's n values.
        let src = unsafe { core::slice::from_raw_parts(codes, n) };
        for (d, &v) in s.counties.iter_mut().zip(src) {
            *d = Location(v);
        }
        s.ncounties = n;
    }
    if let Some(r) = s.rx.as_mut() {
        r.set_counties(&s.counties[..s.ncounties]);
    }
    s.ncounties as c_int
}

/// Audio in.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_nwr_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let State { rx, q, .. } = st();
    let Some(r) = rx.as_mut() else { return };
    // SAFETY: the caller's n samples.
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    r.push(x, &mut |e, raw| take_event(q, e, raw));
}

/// End a message in progress because the audio has stopped (squelch closed).
#[no_mangle]
pub extern "C" fn sbx_nwr_flush() {
    let State { rx, q, .. } = st();
    if let Some(r) = rx.as_mut() {
        r.flush(&mut |e, raw| take_event(q, e, raw));
    }
}

fn take_event(q: &mut Queue, e: Event, raw: &[u8]) {
    let mut m = EMPTY;
    match e {
        Event::Alert { header, for_me } => {
            fill(&mut m, &header, for_me);
        }
        Event::Eom => {
            m.kind = 2;
            m.for_me = 1;
        }
    }
    q.put(m, raw);
}

/// Take the oldest finished message. Copies its fields to `out` and its raw
/// header text (NUL-terminated) to `text` (up to `cap` bytes). Returns 1 if
/// a message was taken, 0 if none.
///
/// # Safety
/// `out` points to a `struct sbx_nwr_msg`; `text` points to `cap` bytes
/// (may be NULL with `cap` 0 to skip the text).
#[no_mangle]
pub unsafe extern "C" fn sbx_nwr_take(out: *mut SbxNwrMsg, text: *mut c_char, cap: c_int) -> c_int {
    if out.is_null() {
        return 0;
    }
    let s = st();
    if s.q.len == 0 {
        return 0;
    }
    let i = s.q.head;
    s.q.head = (s.q.head + 1) % QUEUE;
    s.q.len -= 1;
    let Some(m) = s.q.msgs.get(i).copied() else {
        return 0;
    };
    // SAFETY: out is a valid struct pointer.
    unsafe { core::ptr::write(out, m) };
    if !text.is_null() && cap > 0 {
        let n = (m.text_len as usize).min(cap as usize - 1);
        if let Some(src) = s.q.texts.get(i) {
            // SAFETY: text points to cap bytes.
            let dst = unsafe { core::slice::from_raw_parts_mut(text as *mut u8, cap as usize) };
            dst[..n].copy_from_slice(&src[..n]);
            dst[n] = 0;
        }
    }
    1
}

/// The counts since `sbx_nwr_init`.
///
/// # Safety
/// `out` points to a `struct sbx_nwr_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_nwr_counts(out: *mut SbxNwrCounts) {
    if out.is_null() {
        return;
    }
    let s = st();
    let c = s.rx.as_ref().map(|r| r.counts()).unwrap_or(Counts::default());
    let v = SbxNwrCounts {
        preambles: c.preambles,
        alerts: c.alerts,
        eoms: c.eoms,
        discarded: c.discarded,
        filtered: c.filtered,
        msgs_lost: s.q.lost,
    };
    // SAFETY: out is a valid struct pointer.
    unsafe { core::ptr::write(out, v) };
}

/// 1 if the 1050 Hz NOAA Weather Radio attention tone is present now, else 0.
#[no_mangle]
pub extern "C" fn sbx_nwr_tone() -> c_int {
    st().rx.as_ref().map_or(0, |r| r.tone_on() as c_int)
}

/// The received level (0 when silent; arbitrary units, clamped to a c_int).
#[no_mangle]
pub extern "C" fn sbx_nwr_level() -> c_int {
    st().rx.as_ref().map_or(0, |r| {
        let v = r.level();
        if v <= 0.0 {
            0
        } else if v >= c_int::MAX as f32 {
            c_int::MAX
        } else {
            v as c_int
        }
    })
}

/// Compute an expiry time from an issue time and a valid period, wrapping
/// the day within a year of `year_days` (365 or 366). Writes the expiry
/// day of year (1..=366), hour and minute. Receive-side helper, no state.
///
/// # Safety
/// `out_day`, `out_hour`, `out_min` each point to one value (any may be
/// NULL to skip it).
#[no_mangle]
pub unsafe extern "C" fn sbx_nwr_expiry(
    issue_day: c_int,
    issue_hour: c_int,
    issue_min: c_int,
    purge_min: c_int,
    year_days: c_int,
    out_day: *mut u16,
    out_hour: *mut u8,
    out_min: *mut u8,
) {
    let h = Header {
        org: [0; 3],
        event: [0; 3],
        locations: [Location(0); MAX_LOC],
        loc_count: 0,
        purge_min: purge_min.clamp(0, u16::MAX as c_int) as u16,
        issue_day: issue_day.clamp(1, 366) as u16,
        issue_hour: issue_hour.clamp(0, 23) as u8,
        issue_min: issue_min.clamp(0, 59) as u8,
        station: [0; STATION_MAX],
        station_len: 0,
    };
    let (d, hh, mm) = h.expiry(year_days.clamp(1, 366) as u16);
    // SAFETY: each out pointer is valid or NULL.
    unsafe {
        if !out_day.is_null() {
            core::ptr::write(out_day, d);
        }
        if !out_hour.is_null() {
            core::ptr::write(out_hour, hh);
        }
        if !out_min.is_null() {
            core::ptr::write(out_min, mm);
        }
    }
}
