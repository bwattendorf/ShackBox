//! C interface for the whole-radio logbook (see `include/shackbox_logj.h`
//! and the `logbook` crate's `record`, `journal`, `index`, `status`,
//! `worked` and `merge` modules).
//!
//! The older `shackbox_log.h` (a 256-contact RAM log) is unchanged; this is
//! the larger journal that lives on the card. Everything here is pure: it
//! writes or reads bytes the firmware owns, over memory the caller lends.
//! Integers and pointers only; no float crosses the interface, and nothing
//! keys or tunes.

use core::ffi::{c_char, c_int, c_void, CStr};

use logbook::export::{self, Format, Written};
use logbook::index;
use logbook::journal::{self, JournalReader};
use logbook::merge;
use logbook::record::{
    lotw_prop, lotw_sat_ok, mode_class, service_mode, ModeClass, PropForLotw, Record, TimeSrc,
    CONF_CARD, CONF_EQSL, CONF_LOTW,
};
use logbook::status::{Service, StatusLine, UpState};
use logbook::worked::CallFilter;

unsafe fn text<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        &[]
    } else {
        unsafe { CStr::from_ptr(p) }.to_bytes()
    }
}

unsafe fn in_bytes<'a>(p: *const u8, len: u32) -> Option<&'a [u8]> {
    if p.is_null() {
        None
    } else {
        Some(unsafe { core::slice::from_raw_parts(p, len as usize) })
    }
}

unsafe fn out_bytes<'a>(p: *mut u8, len: u32) -> Option<&'a mut [u8]> {
    if p.is_null() {
        None
    } else {
        Some(unsafe { core::slice::from_raw_parts_mut(p, len as usize) })
    }
}

/// CRC-32 (ISO-HDLC) of a buffer.
///
/// # Safety
/// `data` is null or `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_crc32(data: *const u8, len: u32) -> u32 {
    journal::crc32(unsafe { in_bytes(data, len) }.unwrap_or(&[]))
}

/// The 32-bit call hash the index and the worked-before table use.
///
/// # Safety
/// `call` is NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_call_hash32(call: *const c_char) -> u32 {
    index::call_hash32(unsafe { text(call) })
}

/// The four-class mode kind: 0 CW, 1 PHONE, 2 IMAGE, 3 DATA.
///
/// # Safety
/// `mode` and `submode` are NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_mode_class(mode: *const c_char, submode: *const c_char) -> c_int {
    let c = mode_class(unsafe { text(mode) }, unsafe { text(submode) });
    match c {
        ModeClass::Cw => 0,
        ModeClass::Phone => 1,
        ModeClass::Image => 2,
        ModeClass::Data => 3,
    }
}

/// The LoTW mode name into `out` (NUL-terminated). Length written (not
/// counting the NUL), or -1 if LoTW has no mode for it, or -2 if `out` is
/// too small.
///
/// # Safety
/// `mode`/`submode` NUL-terminated or null; `out` has `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_lotw_mode(
    mode: *const c_char,
    submode: *const c_char,
    out: *mut u8,
    cap: u32,
) -> c_int {
    let Some(name) = service_mode(unsafe { text(mode) }, unsafe { text(submode) }) else {
        return -1;
    };
    let Some(buf) = (unsafe { out_bytes(out, cap) }) else {
        return -2;
    };
    if name.len() + 1 > buf.len() {
        return -2;
    }
    buf[..name.len()].copy_from_slice(name);
    buf[name.len()] = 0;
    name.len() as c_int
}

/// What the LoTW writer does with a PROP_MODE: 0 keep, 1 drop the field,
/// 2 leave the whole contact out (it counts for no award).
///
/// # Safety
/// `prop` is NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_lotw_prop(prop: *const c_char) -> c_int {
    match lotw_prop(unsafe { text(prop) }) {
        PropForLotw::Keep => 0,
        PropForLotw::Drop => 1,
        PropForLotw::ExcludeContact => 2,
    }
}

/// 1 if PROP_MODE and SAT_NAME are an allowed pair for LoTW, else 0.
///
/// # Safety
/// `prop`/`sat_name` are NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_lotw_sat_ok(
    prop: *const c_char,
    sat_name: *const c_char,
) -> c_int {
    lotw_sat_ok(unsafe { text(prop) }, unsafe { text(sat_name) }) as c_int
}

/// A contact as C fills it in, or as it is read back. Strings may be null
/// (empty). `their_park`/`my_park` and the SOTA and WWFF forms carry the
/// activity references; on write the matching SIG fields are filled too.
#[repr(C)]
pub struct Entry {
    pub call: *const c_char,
    pub date: u32,
    pub time: u32,
    pub freq_hz: u32,
    pub freq_rx_hz: u32,
    pub mode: *const c_char,
    pub submode: *const c_char,
    pub rst_sent: *const c_char,
    pub rst_rcvd: *const c_char,
    pub name: *const c_char,
    pub grid: *const c_char,
    pub state: *const c_char,
    pub dxcc: u32,
    pub their_park: *const c_char,
    pub my_park: *const c_char,
    pub their_sota: *const c_char,
    pub my_sota: *const c_char,
    pub their_wwff: *const c_char,
    pub my_wwff: *const c_char,
    pub prop_mode: *const c_char,
    pub sat_name: *const c_char,
    pub tx_pwr: *const c_char,
    pub station_callsign: *const c_char,
    pub operator_call: *const c_char,
    pub my_gridsquare: *const c_char,
    pub my_state: *const c_char,
    pub comment: *const c_char,
    pub id: u32,
    pub rev: u32,
    pub deleted: c_int,
    /// Time source letter: 'G', 'N', 'H' or 'M'.
    pub tsrc: c_char,
    /// Confirmation bits: 1 card, 2 LoTW, 4 eQSL.
    pub conf: u8,
}

unsafe fn record_from(e: &Entry) -> Record {
    let mut r = Record::new();
    unsafe {
        r.call.set_upper(text(e.call));
        r.date = e.date;
        r.time = e.time;
        r.set_freq(e.freq_hz);
        if e.freq_rx_hz != 0 {
            r.set_freq_rx(e.freq_rx_hz);
        }
        r.mode.set_upper(text(e.mode));
        r.submode.set_upper(text(e.submode));
        r.rst_sent.set(text(e.rst_sent));
        r.rst_rcvd.set(text(e.rst_rcvd));
        r.name.set(text(e.name));
        r.grid.set_upper(text(e.grid));
        r.state.set_upper(text(e.state));
        r.dxcc = e.dxcc as u16;
        let their_park = text(e.their_park);
        if !their_park.is_empty() {
            r.set_their_park(their_park);
        }
        let my_park = text(e.my_park);
        if !my_park.is_empty() {
            r.set_my_park(my_park);
        }
        let their_sota = text(e.their_sota);
        if !their_sota.is_empty() {
            r.set_their_sota(their_sota);
        }
        let my_sota = text(e.my_sota);
        if !my_sota.is_empty() {
            r.set_my_sota(my_sota);
        }
        let their_wwff = text(e.their_wwff);
        if !their_wwff.is_empty() {
            r.set_their_wwff(their_wwff);
        }
        let my_wwff = text(e.my_wwff);
        if !my_wwff.is_empty() {
            r.set_my_wwff(my_wwff);
        }
        r.prop_mode.set_upper(text(e.prop_mode));
        r.sat_name.set_upper(text(e.sat_name));
        r.tx_pwr.set(text(e.tx_pwr));
        r.station_callsign.set_upper(text(e.station_callsign));
        r.operator.set_upper(text(e.operator_call));
        r.my_gridsquare.set_upper(text(e.my_gridsquare));
        r.my_state.set_upper(text(e.my_state));
        r.comment.set(text(e.comment));
        r.id = e.id;
        r.rev = e.rev as u16;
        r.deleted = e.deleted != 0;
        r.tsrc = TimeSrc::from_letter(e.tsrc as u8);
        r.conf = e.conf & (CONF_CARD | CONF_LOTW | CONF_EQSL);
    }
    r
}

/// Write a contact as one journal line into `out`. Bytes written, or -1
/// (null entry) or -2 (buffer too small). 512 bytes suits a normal contact.
///
/// # Safety
/// `e` points to a filled entry (its strings NUL-terminated or null); `out`
/// has `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_write(e: *const Entry, out: *mut u8, cap: u32) -> c_int {
    let Some(e) = (unsafe { e.as_ref() }) else {
        return -1;
    };
    let Some(buf) = (unsafe { out_bytes(out, cap) }) else {
        return -1;
    };
    let rec = unsafe { record_from(e) };
    journal::write_record(&rec, buf).map_or(-2, |n| n as c_int)
}

/// Scratch holding a read record's strings as NUL-terminated C text, so the
/// `Entry` handed to the callback can point into it. One per in-flight read.
/// (No `derive(Default)`: `comment` is longer than 32 bytes, which arrays
/// cannot derive.)
struct Scratch {
    call: [u8; 14],
    mode: [u8; 13],
    submode: [u8; 17],
    rst_sent: [u8; 9],
    rst_rcvd: [u8; 9],
    name: [u8; 25],
    grid: [u8; 9],
    state: [u8; 9],
    their_park: [u8; 17],
    my_park: [u8; 17],
    their_sota: [u8; 11],
    my_sota: [u8; 11],
    their_wwff: [u8; 13],
    my_wwff: [u8; 13],
    prop_mode: [u8; 11],
    sat_name: [u8; 17],
    tx_pwr: [u8; 9],
    station_callsign: [u8; 14],
    operator_call: [u8; 14],
    my_gridsquare: [u8; 9],
    my_state: [u8; 9],
    comment: [u8; 41],
}

impl Scratch {
    fn new() -> Self {
        Scratch {
            call: [0; 14],
            mode: [0; 13],
            submode: [0; 17],
            rst_sent: [0; 9],
            rst_rcvd: [0; 9],
            name: [0; 25],
            grid: [0; 9],
            state: [0; 9],
            their_park: [0; 17],
            my_park: [0; 17],
            their_sota: [0; 11],
            my_sota: [0; 11],
            their_wwff: [0; 13],
            my_wwff: [0; 13],
            prop_mode: [0; 11],
            sat_name: [0; 17],
            tx_pwr: [0; 9],
            station_callsign: [0; 14],
            operator_call: [0; 14],
            my_gridsquare: [0; 9],
            my_state: [0; 9],
            comment: [0; 41],
        }
    }
}

fn put(dst: &mut [u8], src: &[u8]) -> *const c_char {
    let n = src.len().min(dst.len().saturating_sub(1));
    dst[..n].copy_from_slice(&src[..n]);
    dst[n] = 0;
    dst.as_ptr() as *const c_char
}

struct ReadCtx {
    cb: extern "C" fn(*const Entry, *mut c_void),
    user: *mut c_void,
}

fn emit(rec: &Record, ctx: &ReadCtx) {
    let mut s = Scratch::new();
    let e = Entry {
        call: put(&mut s.call, rec.call.as_bytes()),
        date: rec.date,
        time: rec.time,
        freq_hz: rec.freq_hz,
        freq_rx_hz: rec.freq_rx_hz,
        mode: put(&mut s.mode, rec.mode.as_bytes()),
        submode: put(&mut s.submode, rec.submode.as_bytes()),
        rst_sent: put(&mut s.rst_sent, rec.rst_sent.as_bytes()),
        rst_rcvd: put(&mut s.rst_rcvd, rec.rst_rcvd.as_bytes()),
        name: put(&mut s.name, rec.name.as_bytes()),
        grid: put(&mut s.grid, rec.grid.as_bytes()),
        state: put(&mut s.state, rec.state.as_bytes()),
        dxcc: rec.dxcc as u32,
        their_park: put(&mut s.their_park, rec.pota_ref.as_bytes()),
        my_park: put(&mut s.my_park, rec.my_pota_ref.as_bytes()),
        their_sota: put(&mut s.their_sota, rec.sota_ref.as_bytes()),
        my_sota: put(&mut s.my_sota, rec.my_sota_ref.as_bytes()),
        their_wwff: put(&mut s.their_wwff, rec.wwff_ref.as_bytes()),
        my_wwff: put(&mut s.my_wwff, rec.my_wwff_ref.as_bytes()),
        prop_mode: put(&mut s.prop_mode, rec.prop_mode.as_bytes()),
        sat_name: put(&mut s.sat_name, rec.sat_name.as_bytes()),
        tx_pwr: put(&mut s.tx_pwr, rec.tx_pwr.as_bytes()),
        station_callsign: put(&mut s.station_callsign, rec.station_callsign.as_bytes()),
        operator_call: put(&mut s.operator_call, rec.operator.as_bytes()),
        my_gridsquare: put(&mut s.my_gridsquare, rec.my_gridsquare.as_bytes()),
        my_state: put(&mut s.my_state, rec.my_state.as_bytes()),
        comment: put(&mut s.comment, rec.comment.as_bytes()),
        id: rec.id,
        rev: rec.rev as u32,
        deleted: rec.deleted as c_int,
        tsrc: rec.tsrc.letter() as c_char,
        conf: rec.conf,
    };
    (ctx.cb)(&e, ctx.user);
}

/// Read ADIF from `data` and call `cb(&entry, user)` for each whole record.
/// `require_ck` nonzero reads our journal (every record needs a matching
/// APP_SHACKBOX_CK); zero reads an import (another program's records, no
/// check, are taken when they parse whole). `line` is the caller's line
/// buffer (512+ bytes). Returns the number of records read, or -1 on a bad
/// argument; `*skipped` (if not null) gets the number skipped.
///
/// # Safety
/// `data`/`line` point to the stated readable/writable bytes; `cb` is a
/// valid function pointer.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_read(
    data: *const u8,
    len: u32,
    line: *mut u8,
    line_cap: u32,
    require_ck: c_int,
    cb: extern "C" fn(*const Entry, *mut c_void),
    user: *mut c_void,
    skipped: *mut u32,
) -> c_int {
    let (Some(bytes), Some(buf)) = (unsafe { in_bytes(data, len) }, unsafe {
        out_bytes(line, line_cap)
    }) else {
        return -1;
    };
    let ctx = ReadCtx { cb, user };
    let mut count: c_int = 0;
    let mut reader = if require_ck != 0 {
        JournalReader::new(buf)
    } else {
        JournalReader::lenient(buf)
    };
    reader.feed(bytes, |rec| {
        count += 1;
        emit(rec, &ctx);
    });
    reader.finish();
    if let Some(sk) = unsafe { skipped.as_mut() } {
        *sk = reader.skipped();
    }
    count
}

/// Parse one record `rec[0..n]` and fill its import-dedup key: `*call_hash`
/// (the call), `*band` (the ADIF band id, 255 unknown), `*cls` (0 CW, 1
/// PHONE, 2 IMAGE, 3 DATA) and `*stamp` (a linear seconds count, see
/// `logbook::record::import_stamp`). Two records are the same contact (as
/// `Record::same_import`) when call/band/cls match and the stamps differ by
/// 1800 or less. Returns 2 (a contact with a real date/time, so dedup can
/// use the stamp), 1 (a contact but no usable time: keep it, never dedup),
/// or 0 (no call: skip and report). `line` is a 512+ byte parse scratch.
///
/// # Safety
/// `rec`/`line` and the out pointers are the stated readable/writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_import_key(
    rec: *const u8,
    n: u32,
    line: *mut u8,
    line_cap: u32,
    call_hash: *mut u32,
    band: *mut c_int,
    cls: *mut c_int,
    stamp: *mut i64,
) -> c_int {
    let (Some(bytes), Some(scratch)) = (unsafe { in_bytes(rec, n) }, unsafe {
        out_bytes(line, line_cap)
    }) else {
        return 0;
    };
    let mut result: c_int = 0;
    let mut reader = JournalReader::lenient(scratch);
    reader.feed(bytes, |r| {
        if r.call.is_empty() {
            result = 0;
            return;
        }
        let h = index::call_hash32(r.call.as_bytes());
        let b = logbook::band::id(r.band.as_bytes()) as c_int;
        let c = match r.class() {
            ModeClass::Cw => 0,
            ModeClass::Phone => 1,
            ModeClass::Image => 2,
            ModeClass::Data => 3,
        };
        if let Some(ch) = unsafe { call_hash.as_mut() } {
            *ch = h;
        }
        if let Some(bb) = unsafe { band.as_mut() } {
            *bb = b;
        }
        if let Some(cc) = unsafe { cls.as_mut() } {
            *cc = c;
        }
        match logbook::record::import_stamp(r.date, r.time) {
            Some(s) => {
                if let Some(st) = unsafe { stamp.as_mut() } {
                    *st = s;
                }
                result = 2;
            }
            None => {
                if let Some(st) = unsafe { stamp.as_mut() } {
                    *st = 0;
                }
                result = 1;
            }
        }
    });
    reader.finish();
    result
}

/// The upload format for an export code: 0 Full ADIF, 1 POTA, 2 WWFF,
/// 3 SOTA, 4 TQSL (what the ARRL's TQSL signs). None for an unknown code.
fn export_format(code: c_int) -> Option<Format> {
    match code {
        0 => Some(Format::Full),
        1 => Some(Format::Pota),
        2 => Some(Format::Wwff),
        3 => Some(Format::Sota),
        4 => Some(Format::Tqsl),
        _ => None,
    }
}

/// Write a format's ADIF header into `out`. Returns the length, or -1 (an
/// unknown format, or the buffer is too small). The LOG app writes this once
/// at the top of an export file (crates/logbook `export`).
///
/// # Safety
/// `out` is `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_export_header(format: c_int, out: *mut u8, cap: u32) -> c_int {
    let (Some(fmt), Some(buf)) = (export_format(format), unsafe { out_bytes(out, cap) }) else {
        return -1;
    };
    match export::write_header(fmt, buf) {
        Some(n) => n as c_int,
        None => -1,
    }
}

/// Write one contact `rec[0..n]` (one ADIF record) for `format` into `out`,
/// but only if its date is in `[from, to]` (a bound of 0 is open). `my_call`
/// fills STATION_CALLSIGN/OPERATOR when the record's own is empty. `line` is
/// a 512+ byte scratch buffer for the parse. Returns the bytes written, 0 if
/// the record is out of the range or does not belong in this format, or -1
/// (a bad argument, or the output buffer is too small). The record is parsed
/// leniently, so both our journal records and an imported one are accepted.
///
/// # Safety
/// `rec`/`line`/`out` point to the stated readable/writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_export_record(
    rec: *const u8,
    n: u32,
    format: c_int,
    my_call: *const c_char,
    from: u32,
    to: u32,
    line: *mut u8,
    line_cap: u32,
    out: *mut u8,
    cap: u32,
) -> c_int {
    let (Some(fmt), Some(bytes), Some(scratch), Some(obuf)) = (
        export_format(format),
        unsafe { in_bytes(rec, n) },
        unsafe { out_bytes(line, line_cap) },
        unsafe { out_bytes(out, cap) },
    ) else {
        return -1;
    };
    let mc = unsafe { text(my_call) };
    let mut result: c_int = 0; // no record parsed, or out of range: skipped
    let mut reader = JournalReader::lenient(scratch);
    reader.feed(bytes, |r| {
        if !export::in_range(r.date, from, to) {
            return;
        }
        result = match export::write_record(r, fmt, mc, obuf) {
            Written::Bytes(k) => k as c_int,
            Written::Skipped => 0,
            Written::TooSmall => -1,
        };
    });
    reader.finish();
    result
}

/// Add `call` to a Bloom filter whose bit array is `bits`/`len`.
///
/// # Safety
/// `bits` is `len` writable bytes; `call` is NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_filter_add(bits: *mut u8, len: u32, call: *const c_char) {
    let Some(b) = (unsafe { out_bytes(bits, len) }) else {
        return;
    };
    CallFilter::new(b).add(unsafe { text(call) });
}

/// 1 if `call` may have been added (settle with the table), 0 if it was
/// definitely never added.
///
/// # Safety
/// `bits` is `len` readable bytes; `call` is NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_filter_maybe(
    bits: *const u8,
    len: u32,
    call: *const c_char,
) -> c_int {
    // CallFilter reads through a &mut slice; a local copy is not needed since
    // `maybe` does not write. Rebuild a filter over a read-only view.
    let Some(b) = (unsafe { in_bytes(bits, len) }) else {
        return 0;
    };
    logbook::worked::maybe(b, unsafe { text(call) }) as c_int
}

/// The band id (0..`band::COUNT`, or `band::NONE` = 255 for an unknown
/// band) a transmit frequency in Hz falls in; the worked-before table keys
/// on it.
#[no_mangle]
pub extern "C" fn sbx_logj_band_id(freq_hz: u32) -> c_int {
    logbook::band::id(logbook::band::name(freq_hz).as_bytes()) as c_int
}

/// The call hash of a 16-byte call-table entry (the binary-search key).
///
/// # Safety
/// `entry` is null or `SBX_LOGJ_CALLTABLE_ENTRY` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_calltable_hash(entry: *const u8) -> u32 {
    let Some(b) = (unsafe { in_bytes(entry, logbook::worked::ENTRY as u32) }) else {
        return 0;
    };
    let Ok(a) = <&[u8; logbook::worked::ENTRY]>::try_from(b) else {
        return 0;
    };
    logbook::worked::Entry::from_bytes(a).hash
}

/// 1 if a 16-byte call-table entry shows the call worked on `band` (from
/// [`sbx_logj_band_id`]) and `class` (0 CW, 1 PHONE, 2 IMAGE, 3 DATA),
/// else 0.
///
/// # Safety
/// `entry` is null or `SBX_LOGJ_CALLTABLE_ENTRY` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_calltable_worked(
    entry: *const u8,
    band: c_int,
    class: c_int,
) -> c_int {
    let Some(b) = (unsafe { in_bytes(entry, logbook::worked::ENTRY as u32) }) else {
        return 0;
    };
    let Ok(a) = <&[u8; logbook::worked::ENTRY]>::try_from(b) else {
        return 0;
    };
    let mc = match class {
        0 => ModeClass::Cw,
        1 => ModeClass::Phone,
        2 => ModeClass::Image,
        3 => ModeClass::Data,
        _ => return 0,
    };
    if !(0..=0xFF).contains(&band) {
        return 0;
    }
    logbook::worked::Entry::from_bytes(a)
        .worked
        .has(band as u8, mc) as c_int
}

/// Check an index file against the number of records the log holds now.
/// 0 good, -1 not an index, -2 short, -3 stale (wrong count), -4 bad CRC.
///
/// # Safety
/// `file` is null or `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_index_check(
    file: *const u8,
    len: u32,
    records_now: u32,
) -> c_int {
    let Some(f) = (unsafe { in_bytes(file, len) }) else {
        return -1;
    };
    match index::check(f, records_now) {
        Ok(_) => 0,
        Err(index::Bad::NotIndex) => -1,
        Err(index::Bad::Short) => -2,
        Err(index::Bad::Stale) => -3,
        Err(index::Bad::Crc) => -4,
    }
}

fn service_of(n: c_int) -> Option<Service> {
    Some(match n {
        0 => Service::Lotw,
        1 => Service::Qrz,
        2 => Service::Clublog,
        3 => Service::Eqsl,
        4 => Service::Hamqth,
        5 => Service::Wavelog,
        _ => return None,
    })
}

fn service_code(s: Service) -> c_int {
    match s {
        Service::Lotw => 0,
        Service::Qrz => 1,
        Service::Clublog => 2,
        Service::Eqsl => 3,
        Service::Hamqth => 4,
        Service::Wavelog => 5,
    }
}

fn state_of(n: c_int) -> Option<UpState> {
    Some(match n {
        0 => UpState::Waiting,
        1 => UpState::Sent,
        2 => UpState::Done,
        3 => UpState::Refused,
        4 => UpState::Held,
        5 => UpState::Confirmed,
        _ => return None,
    })
}

fn state_code(s: UpState) -> c_int {
    match s {
        UpState::Waiting => 0,
        UpState::Sent => 1,
        UpState::Done => 2,
        UpState::Refused => 3,
        UpState::Held => 4,
        UpState::Confirmed => 5,
    }
}

/// Write a status line into `out`. service and state are the codes above.
/// Bytes written, or -1 (bad code) or -2 (buffer too small).
///
/// # Safety
/// `out` is `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_status_write(
    id: u32,
    rev: u32,
    service: c_int,
    state: c_int,
    yyyymmdd: u32,
    out: *mut u8,
    cap: u32,
) -> c_int {
    let (Some(svc), Some(st)) = (service_of(service), state_of(state)) else {
        return -1;
    };
    let Some(buf) = (unsafe { out_bytes(out, cap) }) else {
        return -2;
    };
    let line = StatusLine {
        id,
        rev: rev as u16,
        service: svc,
        state: st,
        yyyymmdd,
    };
    line.write(buf).map_or(-2, |n| n as c_int)
}

/// Parse a status line. 0 and fills the out params, or -1 (bad line). Any
/// out pointer may be null.
///
/// # Safety
/// `line` is `len` readable bytes; each out pointer is null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_status_parse(
    line: *const u8,
    len: u32,
    id: *mut u32,
    rev: *mut u32,
    service: *mut c_int,
    state: *mut c_int,
    yyyymmdd: *mut u32,
) -> c_int {
    let Some(bytes) = (unsafe { in_bytes(line, len) }) else {
        return -1;
    };
    let Some(l) = StatusLine::parse(bytes) else {
        return -1;
    };
    unsafe {
        if let Some(p) = id.as_mut() {
            *p = l.id;
        }
        if let Some(p) = rev.as_mut() {
            *p = l.rev as u32;
        }
        if let Some(p) = service.as_mut() {
            *p = service_code(l.service);
        }
        if let Some(p) = state.as_mut() {
            *p = state_code(l.state);
        }
        if let Some(p) = yyyymmdd.as_mut() {
            *p = l.yyyymmdd;
        }
    }
    0
}

/// 1 if an ADIF file's header names LoTW as its PROGRAMID (so a LoTW
/// confirmation may be trusted from it), else 0.
///
/// # Safety
/// `data` is null or `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logj_file_is_lotw(data: *const u8, len: u32) -> c_int {
    merge::file_is_lotw(unsafe { in_bytes(data, len) }.unwrap_or(&[])) as c_int
}
