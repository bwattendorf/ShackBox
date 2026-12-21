//! C interface for the net finder and net calendar (see
//! `include/shackbox_netfinder.h`, the `netfinder` crate and docs/NETS.md).
//!
//! The list lives in memory the caller lends (`sbx_net_work_size`,
//! `sbx_net_work_init`, `sbx_net_work_done`, see `work.rs`), so it costs
//! nothing while the NETS page is closed. Import a CSV in pieces as it
//! comes off the card or out of an upload, export it a row at a time, edit
//! nets, and ask when nets start, which are on now and which reminders are
//! due. Joining a net only tunes: `struct sbx_net` has no transmit, PTT or
//! power field. Times are `int64_t` seconds since 1970 UTC. Integers and
//! pointers only; one task.

use crate::work;
use core::ffi::{c_char, c_int, c_void};
use netfinder::csv::{self, Buf, Importer, RowError};
use netfinder::sched::{self, Event, Kind, Meeting};
use netfinder::{
    zones, Book, Mode, Net, PutError, Repeat, Rule, Text, TzSel, Zone, CALL_LEN, NAME_LEN,
    NOTES_LEN,
};

/// Most nets in the list.
pub const SBX_NET_MAX: usize = 64;
/// A buffer this big always holds one exported row and its NUL.
pub const SBX_NET_ROW_MAX: usize = 352;

struct St {
    book: Book<SBX_NET_MAX>,
    imp: Importer,
    radio: Zone,
}

const TAG: u32 = 0x4e45_5431; // "NET1"

/// C: `struct sbx_net`.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SbxNet {
    pub freq_hz: u32,
    /// SBX_NET_MODE_*.
    pub mode: i32,
    pub offset_hz: i32,
    /// Tenths of a Hz, 0 none.
    pub tone_dhz: i32,
    /// 0 daily, 1 weekly, 2 monthly.
    pub repeat: i32,
    /// Weekly: day mask (bit 0 Sunday .. bit 6 Saturday). Monthly: weeks
    /// (bit 0 first .. bit 4 fifth, bit 5 last).
    pub days: i32,
    /// Monthly: 0 Sunday .. 6 Saturday.
    pub weekday: i32,
    pub start_min: i32,
    pub dur_min: i32,
    /// 0 UTC, 1 fixed offset, 2 named zone, 3 the radio's local time.
    pub tz_kind: i32,
    /// Fixed: minutes east of UTC. Named: the zone id.
    pub tz_value: i32,
    pub follow: i32,
    pub remind_min: i32,
    pub name: [u8; NAME_LEN + 1],
    pub net_control: [u8; CALL_LEN + 1],
    pub notes: [u8; NOTES_LEN + 1],
}

impl Default for SbxNet {
    fn default() -> Self {
        to_c(&Net::EMPTY)
    }
}

/// C: `struct sbx_net_event`.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxNetEvent {
    pub net: i32,
    /// 0 reminder, 1 the net starts now.
    pub kind: i32,
    pub at: i64,
    pub start: i64,
}

fn copy_text<const N: usize, const M: usize>(t: &Text<N>, out: &mut [u8; M]) {
    *out = [0; M];
    for (d, &s) in out.iter_mut().zip(t.as_bytes()).take(M.saturating_sub(1)) {
        *d = s;
    }
}

fn text_of<const N: usize, const M: usize>(b: &[u8; M]) -> Text<N> {
    let end = b.iter().position(|&c| c == 0).unwrap_or(M);
    Text::new(b.get(..end).unwrap_or(&[]))
}

fn to_c(n: &Net) -> SbxNet {
    let (repeat, days, weekday) = match n.repeat {
        Repeat::Daily => (0, 0, 0),
        Repeat::Weekly(m) => (1, i32::from(m), 0),
        Repeat::Monthly { weeks, weekday } => (2, i32::from(weeks), i32::from(weekday)),
    };
    let (tz_kind, tz_value) = match n.tz {
        TzSel::Utc => (0, 0),
        TzSel::Fixed(m) => (1, i32::from(m)),
        TzSel::Named(id) => (2, i32::from(id)),
        TzSel::Radio => (3, 0),
    };
    let mut c = SbxNet {
        freq_hz: n.freq_hz,
        mode: n.mode as i32,
        offset_hz: n.offset_hz,
        tone_dhz: i32::from(n.tone_dhz),
        repeat,
        days,
        weekday,
        start_min: i32::from(n.start_min),
        dur_min: i32::from(n.dur_min),
        tz_kind,
        tz_value,
        follow: i32::from(n.follow),
        remind_min: i32::from(n.remind_min),
        name: [0; NAME_LEN + 1],
        net_control: [0; CALL_LEN + 1],
        notes: [0; NOTES_LEN + 1],
    };
    copy_text(&n.name, &mut c.name);
    copy_text(&n.net_control, &mut c.net_control);
    copy_text(&n.notes, &mut c.notes);
    c
}

fn from_c(c: &SbxNet) -> Option<Net> {
    let u8_of = |v: i32| u8::try_from(v).ok();
    let u16_of = |v: i32| u16::try_from(v).ok();
    let repeat = match c.repeat {
        0 => Repeat::Daily,
        1 => Repeat::Weekly(u8_of(c.days)?),
        2 => Repeat::Monthly {
            weeks: u8_of(c.days)?,
            weekday: u8_of(c.weekday)?,
        },
        _ => return None,
    };
    let tz = match c.tz_kind {
        0 => TzSel::Utc,
        1 => TzSel::Fixed(i16::try_from(c.tz_value).ok()?),
        2 => TzSel::Named(u8_of(c.tz_value)?),
        3 => TzSel::Radio,
        _ => return None,
    };
    let n = Net {
        name: text_of(&c.name),
        freq_hz: c.freq_hz,
        mode: Mode::from_code(u8_of(c.mode)?)?,
        offset_hz: c.offset_hz,
        tone_dhz: u16_of(c.tone_dhz)?,
        repeat,
        start_min: u16_of(c.start_min)?,
        dur_min: u16_of(c.dur_min)?,
        tz,
        net_control: text_of(&c.net_control),
        notes: text_of(&c.notes),
        follow: match c.follow {
            0 => false,
            1 => true,
            _ => return None,
        },
        remind_min: u16_of(c.remind_min)?,
    };
    n.is_valid().then_some(n)
}

/// # Safety
/// `w` is null or an area given to `sbx_net_work_init`; one task.
unsafe fn on<R>(w: *mut c_void, bad: R, f: impl FnOnce(&mut St) -> R) -> R {
    // SAFETY: as the caller promises.
    match unsafe { work::get::<St>(w, TAG) } {
        Some(s) => f(s),
        None => bad,
    }
}

/// Bytes `sbx_net_work_init` needs (about 10 kB).
#[no_mangle]
pub extern "C" fn sbx_net_work_size() -> u32 {
    work::size::<St>()
}

/// Make an empty list in `mem` (`len` bytes, any alignment; the caller's
/// until `sbx_net_work_done`), the radio's zone UTC. 0, -1 `mem` is null,
/// -2 `len` is under `sbx_net_work_size()` (nothing written).
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; every field is written in place (the
    // list is ~10 kB, more than a task stack should carry).
    unsafe {
        work::place::<St>(mem, len, TAG, |p| {
            Book::init_at(core::ptr::addr_of_mut!((*p).book));
            core::ptr::addr_of_mut!((*p).imp).write(Importer::new());
            core::ptr::addr_of_mut!((*p).radio).write(Zone {
                std_min: 0,
                rule: Rule::None,
            });
        })
    }
}

/// Mark `w` unused (later calls with it are refused); the caller may then
/// free it. Export the list first.
///
/// # Safety
/// `w` is null or an area given to `sbx_net_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_work_done(w: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<St>(w, TAG) }
}

/// Empty the list.
///
/// # Safety
/// As `sbx_net_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_clear(w: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { on(w, (), |s| s.book.clear()) }
}

/// The radio's own zone (standard offset, minutes east; rule 0 none, 1
/// US/Canada, 2 EU, 3 south-east Australia, 4 New Zealand, 255 unknown),
/// used by nets whose time is "LOCAL". 0, or -1.
///
/// # Safety
/// As `sbx_net_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_set_radio_zone(w: *mut c_void, std_min: i32, rule: i32) -> c_int {
    let (Ok(std_min), Some(rule)) = (
        i16::try_from(std_min),
        u8::try_from(rule).ok().and_then(Rule::from_code),
    ) else {
        return -1;
    };
    if std_min.unsigned_abs() > 14 * 60 {
        return -1;
    }
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |s| {
            s.radio = Zone { std_min, rule };
            0
        })
    }
}

/// Start reading a CSV file (the list is kept: rows are added to it, the
/// same net replaced).
///
/// # Safety
/// As `sbx_net_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_import_begin(w: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { on(w, (), |s| s.imp = Importer::new()) }
}

/// The next `n` bytes of the file. 0, or -1.
///
/// # Safety
/// As `sbx_net_work_done`; `data` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_import_feed(w: *mut c_void, data: *const u8, n: u32) -> c_int {
    if data.is_null() && n > 0 {
        return -1;
    }
    // SAFETY: as the caller promises.
    let bytes = if n == 0 {
        &[][..]
    } else {
        unsafe { core::slice::from_raw_parts(data, n as usize) }
    };
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |s| {
            s.imp.feed(bytes, &mut s.book);
            0
        })
    }
}

/// The end of the file: rows added or folded into the list, or -1.
///
/// # Safety
/// As `sbx_net_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_import_end(w: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |s| {
            c_int::try_from(s.imp.finish(&mut s.book)).unwrap_or(c_int::MAX)
        })
    }
}

/// Counts of the import: new nets, nets that replaced the same net, rows
/// skipped. Any pointer may be NULL.
///
/// # Safety
/// As `sbx_net_work_done`; the pointers NULL or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_import_stats(
    w: *mut c_void,
    added: *mut u32,
    folded: *mut u32,
    errors: *mut u32,
) {
    // SAFETY: as the caller promises.
    unsafe {
        on(w, (), |s| {
            for (p, v) in [
                (added, s.imp.added),
                (folded, s.imp.folded),
                (errors, s.imp.errors),
            ] {
                if let Some(p) = p.as_mut() {
                    *p = v;
                }
            }
        })
    }
}

/// The `i`th skipped row kept (at most SBX_NET_KEPT_ERRORS): its line and
/// the reason (SBX_NET_E_*). 0, or -1.
///
/// # Safety
/// As `sbx_net_work_done`; `line` and `reason` NULL or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_import_error(
    w: *mut c_void,
    i: u32,
    line: *mut u32,
    reason: *mut i32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |s| match s.imp.error(i as usize) {
            Some((l, e)) => {
                if let Some(p) = line.as_mut() {
                    *p = l;
                }
                if let Some(p) = reason.as_mut() {
                    *p = e as i32;
                }
                0
            }
            None => -1,
        })
    }
}

/// Nets in the list, or -1.
///
/// # Safety
/// As `sbx_net_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_count(w: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { on(w, -1, |s| s.book.len() as c_int) }
}

/// Net `i`. 0, or -1.
///
/// # Safety
/// As `sbx_net_work_done`; `out` NULL or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_get(w: *mut c_void, i: u32, out: *mut SbxNet) -> c_int {
    // SAFETY: as the caller promises.
    let Some(out) = (unsafe { out.as_mut() }) else {
        return -1;
    };
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |s| match s.book.get(i as usize) {
            Some(n) => {
                *out = to_c(n);
                0
            }
            None => -1,
        })
    }
}

/// Replace net `i`, or add one when `i` is the count (an edit or a new net
/// on the radio or the web page). The index it is at, or -1 a field out of
/// range (texts are cleaned: control characters to spaces, non-ASCII to
/// `?`), -2 the list is full, -3 no such index.
///
/// # Safety
/// As `sbx_net_work_done`; `net` NULL or readable.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_put(w: *mut c_void, i: u32, net: *const SbxNet) -> c_int {
    // SAFETY: as the caller promises.
    let Some(c) = (unsafe { net.as_ref() }) else {
        return -1;
    };
    let Some(n) = from_c(c) else { return -1 };
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -3, |s| {
            let r = if i as usize == s.book.len() {
                if s.book.len() >= SBX_NET_MAX {
                    Err(PutError::Full)
                } else {
                    // A new net is added even if another of the same name
                    // and frequency exists (the operator asked for it).
                    s.book.add_new(n)
                }
            } else {
                s.book.put(i as usize, n).map(|()| i as usize)
            };
            match r {
                Ok(k) => k as c_int,
                Err(PutError::Invalid) => -1,
                Err(PutError::Full) => -2,
                Err(PutError::Index) => -3,
            }
        })
    }
}

/// Remove net `i` (the later ones move down). 0, or -1.
///
/// # Safety
/// As `sbx_net_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_remove(w: *mut c_void, i: u32) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |s| {
            if s.book.remove(i as usize).is_ok() {
                0
            } else {
                -1
            }
        })
    }
}

fn finish(b: Buf<'_>) -> c_int {
    // Room for the NUL too.
    if b.over || b.len >= b.buf.len() {
        if let Some(f) = b.buf.first_mut() {
            *f = 0;
        }
        return -1;
    }
    let len = b.len;
    if let Some(z) = b.buf.get_mut(len) {
        *z = 0;
    }
    len as c_int
}

unsafe fn out_buf<'a>(out: *mut c_char, cap: u32) -> Option<&'a mut [u8]> {
    if out.is_null() || cap == 0 {
        None
    } else {
        // SAFETY: the caller gives `cap` writable bytes.
        Some(unsafe { core::slice::from_raw_parts_mut(out.cast::<u8>(), cap as usize) })
    }
}

/// The CSV header row with its CRLF, NUL-terminated: its length, or -1 if
/// it (and the NUL) does not fit.
///
/// # Safety
/// `out` NULL or `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_export_header(out: *mut c_char, cap: u32) -> c_int {
    // SAFETY: as the caller promises.
    let Some(o) = (unsafe { out_buf(out, cap) }) else {
        return -1;
    };
    let mut b = Buf::new(o);
    csv::write_header(&mut b);
    finish(b)
}

/// Net `i` as one CSV row with its CRLF, NUL-terminated: its length, or -1
/// (no such net, or it does not fit: SBX_NET_ROW_MAX bytes always do).
///
/// # Safety
/// As `sbx_net_work_done`; `out` NULL or `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_export_row(
    w: *mut c_void,
    i: u32,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(o) = (unsafe { out_buf(out, cap) }) else {
        return -1;
    };
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |s| {
            let Some(n) = s.book.get(i as usize) else {
                return -1;
            };
            let mut b = Buf::new(o);
            csv::write_row(&mut b, n);
            finish(b)
        })
    }
}

/// When net `i` next starts at or after `after`. 0, or -1.
///
/// # Safety
/// As `sbx_net_work_done`; `start` NULL or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_next_start(
    w: *mut c_void,
    i: u32,
    after: i64,
    start: *mut i64,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(start) = (unsafe { start.as_mut() }) else {
        return -1;
    };
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |s| {
            match s
                .book
                .get(i as usize)
                .and_then(|n| sched::next_start(n, after, s.radio))
            {
                Some(t) => {
                    *start = t;
                    0
                }
                None => -1,
            }
        })
    }
}

/// Write meetings into the two C arrays.
unsafe fn put_meetings(m: &[Meeting], idx: *mut i32, starts: *mut i64) {
    for (k, m) in m.iter().enumerate() {
        // SAFETY: the caller gives `max` entries and m has at most max.
        unsafe {
            if !idx.is_null() {
                *idx.add(k) = m.net as i32;
            }
            if !starts.is_null() {
                *starts.add(k) = m.start;
            }
        }
    }
}

/// Nets on at `now`: up to `max` of them into `idx` (net index) and
/// `starts` (that meeting's start); returns how many are on (may exceed
/// `max`), or -1.
///
/// # Safety
/// As `sbx_net_work_done`; `idx` and `starts` NULL or `max` entries each.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_on_now(
    w: *mut c_void,
    now: i64,
    idx: *mut i32,
    starts: *mut i64,
    max: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |s| {
            let mut buf = [Meeting { net: 0, start: 0 }; SBX_NET_MAX];
            let found = s.book.on_now(now, s.radio, &mut buf);
            let k = found.min(max as usize).min(SBX_NET_MAX);
            put_meetings(buf.get(..k).unwrap_or(&[]), idx, starts);
            found as c_int
        })
    }
}

/// The next `max` meetings starting at or after `from`, earliest first (a
/// daily net can appear more than once); `followed_only` non-zero for the
/// followed nets only. How many were written, or -1.
///
/// # Safety
/// As `sbx_net_on_now`.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_upcoming(
    w: *mut c_void,
    from: i64,
    followed_only: c_int,
    idx: *mut i32,
    starts: *mut i64,
    max: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |s| {
            let mut buf = [Meeting { net: 0, start: 0 }; SBX_NET_MAX];
            let want = (max as usize).min(SBX_NET_MAX);
            let k = s.book.upcoming(
                from,
                s.radio,
                followed_only != 0,
                buf.get_mut(..want).unwrap_or(&mut []),
            );
            put_meetings(buf.get(..k).unwrap_or(&[]), idx, starts);
            k as c_int
        })
    }
}

/// Reminders and starts of followed nets due after `prev` and up to `now`
/// (the last call's time and this one's; start `prev` at power-up time):
/// at most one of each per net per call. Up to `max` into `out`; returns
/// how many were due (may exceed `max`), or -1.
///
/// # Safety
/// As `sbx_net_work_done`; `out` NULL or `max` entries.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_events(
    w: *mut c_void,
    prev: i64,
    now: i64,
    out: *mut SbxNetEvent,
    max: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |s| {
            let mut buf = [Event {
                net: 0,
                kind: Kind::Start,
                at: 0,
                start: 0,
            }; 2 * SBX_NET_MAX];
            let found = s.book.events(prev, now, s.radio, &mut buf);
            if !out.is_null() {
                let k = found.min(max as usize).min(buf.len());
                for (j, e) in buf.iter().take(k).enumerate() {
                    *out.add(j) = SbxNetEvent {
                        net: e.net as i32,
                        kind: match e.kind {
                            Kind::Remind => 0,
                            Kind::Start => 1,
                        },
                        at: e.at,
                        start: e.start,
                    };
                }
            }
            found as c_int
        })
    }
}

/// When the next event of a followed net is due, strictly after `after`.
/// 0, or -1 (none: nothing followed).
///
/// # Safety
/// As `sbx_net_work_done`; `at` NULL or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_next_event(w: *mut c_void, after: i64, at: *mut i64) -> c_int {
    // SAFETY: as the caller promises.
    let Some(at) = (unsafe { at.as_mut() }) else {
        return -1;
    };
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |s| match s.book.next_event_at(after, s.radio) {
            Some(t) => {
                *at = t;
                0
            }
            None => -1,
        })
    }
}

/// Named zones: ids are 1..this.
#[no_mangle]
pub extern "C" fn sbx_net_zone_count() -> c_int {
    zones::NAMED.len() as c_int
}

/// The id of a zone name ("America/New_York", "ET", ...), or 0.
///
/// # Safety
/// `name` NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_zone_find(name: *const c_char) -> c_int {
    if name.is_null() {
        return 0;
    }
    // SAFETY: as the caller promises.
    let s = unsafe { core::ffi::CStr::from_ptr(name) };
    zones::find(s.to_bytes()).map_or(0, c_int::from)
}

/// The name of zone `id`, NUL-terminated: its length, or -1.
///
/// # Safety
/// `out` NULL or `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_net_zone_name(id: c_int, out: *mut c_char, cap: u32) -> c_int {
    // SAFETY: as the caller promises.
    let Some(o) = (unsafe { out_buf(out, cap) }) else {
        return -1;
    };
    let Some(name) = u8::try_from(id).ok().and_then(zones::name) else {
        if let Some(f) = o.first_mut() {
            *f = 0;
        }
        return -1;
    };
    let mut b = Buf::new(o);
    csv::Out::put(&mut b, name.as_bytes());
    finish(b)
}

// The C header's numbers must match the crate's.
const _: () = {
    assert!(RowError::TooLong as u8 == 1 && RowError::Unterminated as u8 == 15);
    assert!(Mode::Data as u8 == 14);
    assert!(csv::KEPT_ERRORS == 8);
};

#[cfg(test)]
mod tests {
    use super::*;

    fn area() -> Vec<u8> {
        vec![0u8; sbx_net_work_size() as usize + 3]
    }

    #[test]
    fn import_get_put_export_through_c() {
        let mut mem = area();
        let w = mem[3..].as_mut_ptr().cast::<c_void>();
        assert_eq!(unsafe { sbx_net_work_init(w, sbx_net_work_size()) }, 0);
        let csv = b"Name,Frequency,Mode,Days,Time,TimeZone,Follow,Remind\r\nMade-up Net,146.52,FM,Mon,20:00,ET,Y,10\r\nBad,x,FM,Mon,20:00,,,\r\n";
        unsafe {
            sbx_net_import_begin(w);
            for piece in csv.chunks(5) {
                assert_eq!(
                    sbx_net_import_feed(w, piece.as_ptr(), piece.len() as u32),
                    0
                );
            }
            assert_eq!(sbx_net_import_end(w), 1);
        }
        let (mut a, mut f, mut e) = (0u32, 0u32, 0u32);
        unsafe { sbx_net_import_stats(w, &mut a, &mut f, &mut e) };
        assert_eq!((a, f, e), (1, 0, 1));
        let (mut line, mut why) = (0u32, 0i32);
        assert_eq!(
            unsafe { sbx_net_import_error(w, 0, &mut line, &mut why) },
            0
        );
        assert_eq!((line, why), (3, RowError::Frequency as i32));
        let mut n = SbxNet::default();
        assert_eq!(unsafe { sbx_net_get(w, 0, &mut n) }, 0);
        assert_eq!(
            (n.freq_hz, n.tz_kind, n.follow, n.remind_min),
            (146_520_000, 2, 1, 10)
        );
        assert_eq!(&n.name[..12], b"Made-up Net\0");
        // Add a copy as a new net, then a bad one.
        n.start_min = 21 * 60;
        assert_eq!(unsafe { sbx_net_put(w, 1, &n) }, 1);
        n.dur_min = 0;
        assert_eq!(unsafe { sbx_net_put(w, 1, &n) }, -1);
        n.dur_min = 60;
        assert_eq!(unsafe { sbx_net_put(w, 5, &n) }, -3);
        assert_eq!(unsafe { sbx_net_count(w) }, 2);
        let mut row = [0 as c_char; 256];
        let len = unsafe { sbx_net_export_row(w, 1, row.as_mut_ptr(), 256) };
        let text: Vec<u8> = row[..len as usize].iter().map(|&c| c as u8).collect();
        assert_eq!(
            text,
            b"Made-up Net,146.520,FM,,,Mon,21:00,60,America/New_York,,,Y,10\r\n"
        );
        assert_eq!(
            unsafe { sbx_net_export_row(w, 1, row.as_mut_ptr(), len as u32) },
            -1
        );
        assert_eq!(unsafe { sbx_net_remove(w, 0) }, 0);
        assert_eq!(unsafe { sbx_net_count(w) }, 1);
        unsafe { sbx_net_work_done(w) };
        assert_eq!(unsafe { sbx_net_count(w) }, -1);
    }

    #[test]
    fn the_longest_row_fits_row_max() {
        let n = Net {
            name: Text::new(&[b'"'; NAME_LEN]),
            freq_hz: u32::MAX,
            mode: Mode::Dstar,
            offset_hz: -(netfinder::MAX_OFFSET_HZ as i32) + 1,
            tone_dhz: 2541,
            repeat: Repeat::Monthly {
                weeks: 0x3f,
                weekday: 3,
            },
            start_min: 1439,
            dur_min: 1440,
            tz: TzSel::Named(zones::find(b"America/Los_Angeles").unwrap()),
            net_control: Text::new(&[b'"'; CALL_LEN]),
            notes: Text::new(&[b'"'; NOTES_LEN]),
            follow: true,
            remind_min: 1440,
        };
        assert!(n.is_valid());
        let mut buf = [0u8; 1024];
        let mut b = Buf::new(&mut buf);
        csv::write_row(&mut b, &n);
        assert!(b.len < SBX_NET_ROW_MAX, "{}", b.len);
        // every named zone's name is no longer than the one used here
        assert!(zones::NAMED
            .iter()
            .all(|z| z.names[0].len() <= "America/Los_Angeles".len()));
    }

    #[test]
    fn struct_round_trip_and_refusals() {
        let mut n = Net::EMPTY;
        n.name = Text::new(b"X");
        n.freq_hz = 1;
        n.repeat = Repeat::Monthly {
            weeks: 0x21,
            weekday: 3,
        };
        n.tz = TzSel::Fixed(-210);
        let c = to_c(&n);
        assert_eq!(from_c(&c), Some(n));
        for bad in [
            SbxNet { mode: 15, ..c },
            SbxNet { repeat: 3, ..c },
            SbxNet { tz_kind: 4, ..c },
            SbxNet {
                tz_kind: 2,
                tz_value: 0,
                ..c
            },
            SbxNet { follow: 2, ..c },
            SbxNet { days: 0, ..c },
            SbxNet { start_min: -1, ..c },
            SbxNet {
                name: [0; NAME_LEN + 1],
                ..c
            },
        ] {
            assert_eq!(from_c(&bad), None);
        }
        // A name with no NUL is cut at its array.
        let mut full = c;
        full.name = [b'A'; NAME_LEN + 1];
        assert_eq!(from_c(&full).unwrap().name.as_bytes().len(), NAME_LEN);
    }
}
