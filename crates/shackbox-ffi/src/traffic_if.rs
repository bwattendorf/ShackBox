//! C interface for message texts (see `include/shackbox_traffic.h`): the
//! ICS-213 General Message and the ARRL radiogram, built and read as
//! plain text for Winlink, packet and the screen, field by field.
//!
//! One form of each kind, kept here (about 2.6 kB ICS-213, 1.3 kB
//! radiogram). Fields are set and read as text in the same forms the
//! layouts use (`DEC 20`, `TEST P`, `HXA50 HXC`, `ARL 12`), so the C side
//! needs no struct layout. Integers and pointers only. One task.
//!
//! **Nothing here sends anything**: the caller puts the text into a
//! Winlink outbox, a BBS message or the screen.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use emergency::ics213::{Ics213, Problem, RenderError, RenderOpts, MESSAGE_MAX};
use emergency::ics213_text::{
    self, parse_date as ics_date, parse_time as ics_time, BuildError as IcsBuildError,
    BuildOpts as IcsOpts, Label, ParseErrorKind as IcsKind,
};
use emergency::radiogram::{
    self, parse_date as rg_date, time_token, write_date, BuildError as RgBuildError,
    BuildOpts as RgOpts, Check, Field, Handling, ParseErrorKind as RgKind, Precedence, Radiogram,
    Record,
};
use emergency::rgconvert::{self, Options};
use emergency::text::{trim, Body, Out, Text, TextError};

struct Global<T>(UnsafeCell<T>);
// SAFETY: one task, no re-entry (see the module comment).
unsafe impl<T> Sync for Global<T> {}

static ICS: Global<Ics213> = Global(UnsafeCell::new(Ics213::EMPTY));
static RG: Global<Radiogram> = Global(UnsafeCell::new(Radiogram::EMPTY));

fn ics() -> &'static mut Ics213 {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ICS.0.get() }
}

fn rg() -> &'static mut Radiogram {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *RG.0.get() }
}

/// A build or parse error (C: `struct sbx_traffic_error`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxTrafficError {
    /// 1-based input line (parse), 0 when none.
    pub line: u32,
    /// ICS-213: block 1..10; radiogram: `SBX_RG_F_*` (1..13); 0 none.
    pub field: u8,
    /// See the header for each function's kinds.
    pub kind: u8,
    pub reserved: u16,
}

/// What `sbx_rgram_convert` changed (C: `struct sbx_rgram_report`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxRgramReport {
    pub periods: u16,
    pub decimals: u16,
    pub spelled: u16,
    pub dropped: u16,
    pub trailing_x: u8,
    pub reserved: [u8; 3],
}

/// Field set or read.
pub const SBX_TR_OK: c_int = 0;
/// No such field number.
pub const SBX_TR_BAD_FIELD: c_int = -1;
/// Too long, or not printable ASCII.
pub const SBX_TR_TEXT: c_int = -2;
/// The value cannot be read (a date, time, number, precedence ...), or
/// `cap` is too small for `*_get`.
pub const SBX_TR_VALUE: c_int = -3;

unsafe fn bytes<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        &[]
    } else {
        // SAFETY: the caller passes a NUL-terminated string or null.
        unsafe { CStr::from_ptr(p) }.to_bytes()
    }
}

unsafe fn data<'a>(p: *const u8, len: u32) -> &'a [u8] {
    if p.is_null() {
        &[]
    } else {
        // SAFETY: the caller's `len` readable bytes.
        unsafe { core::slice::from_raw_parts(p, len as usize) }
    }
}

/// The caller's buffer less one byte for the NUL, or None.
unsafe fn room<'a>(buf: *mut c_char, cap: u32) -> Option<&'a mut [u8]> {
    if buf.is_null() || cap == 0 {
        return None;
    }
    // SAFETY: the caller's `cap` writable bytes.
    let all = unsafe { core::slice::from_raw_parts_mut(buf.cast::<u8>(), cap as usize) };
    all.split_last_mut().map(|(_, r)| r)
}

/// NUL after `n` bytes written to `buf`.
unsafe fn nul(buf: *mut c_char, n: usize) {
    // SAFETY: `room` kept that byte; n < cap.
    unsafe { buf.cast::<u8>().add(n).write(0) };
}

/// Copy `src` to `buf` with a NUL: length or `SBX_TR_VALUE`.
unsafe fn give(src: &[u8], buf: *mut c_char, cap: u32) -> c_int {
    // SAFETY: the caller's buffer.
    let Some(r) = (unsafe { room(buf, cap) }) else {
        return SBX_TR_VALUE;
    };
    let Some(d) = r.get_mut(..src.len()) else {
        return SBX_TR_VALUE;
    };
    d.copy_from_slice(src);
    // SAFETY: src.len() < cap.
    unsafe { nul(buf, src.len()) };
    src.len() as c_int
}

/// Write with `f` into a scratch buffer, then give it.
unsafe fn give_with(buf: *mut c_char, cap: u32, f: impl FnOnce(&mut Out)) -> c_int {
    let mut tmp = [0u8; 400];
    let mut o = Out::new(&mut tmp);
    f(&mut o);
    let Some(n) = o.done() else {
        return SBX_TR_VALUE;
    };
    // SAFETY: the caller's buffer.
    unsafe { give(tmp.get(..n).unwrap_or(&[]), buf, cap) }
}

fn text_err(_: TextError) -> c_int {
    SBX_TR_TEXT
}

fn set_err(err: *mut SbxTrafficError, e: SbxTrafficError) {
    if !err.is_null() {
        // SAFETY: checked non-null; the caller's struct.
        unsafe { err.write(e) };
    }
}

fn e(line: u32, field: u8, kind: u8) -> SbxTrafficError {
    SbxTrafficError {
        line,
        field,
        kind,
        reserved: 0,
    }
}

// ---------------------------------------------------------------- ICS-213

/// Empty the ICS-213 form.
#[no_mangle]
pub extern "C" fn sbx_ics213_clear() {
    *ics() = Ics213::EMPTY;
}

fn ics_text(f: &mut Ics213, l: Label) -> Option<&mut Text<{ emergency::ics213::NAME_MAX }>> {
    Some(match l {
        Label::Incident => &mut f.incident,
        Label::ToName => &mut f.to.name,
        Label::ToPosition => &mut f.to.position,
        Label::FromName => &mut f.from.name,
        Label::FromPosition => &mut f.from.position,
        Label::ApprovedName => &mut f.approved_by.name,
        Label::ApprovedPosition => &mut f.approved_by.position,
        Label::ApprovedSignature => &mut f.approved_sig,
        Label::RepliedName => &mut f.replied_by.name,
        Label::RepliedPosition => &mut f.replied_by.position,
        Label::RepliedSignature => &mut f.replied_sig,
        _ => return None,
    })
}

fn ics_body(f: &mut Ics213, l: Label) -> Option<&mut Body<MESSAGE_MAX>> {
    match l {
        Label::Message => Some(&mut f.message),
        Label::Reply => Some(&mut f.reply),
        _ => None,
    }
}

/// Set ICS-213 field `field` (`SBX_ICS_*`) from `value` (NUL-terminated,
/// null = empty). Dates `YYYY-MM-DD` or `MM/DD/YYYY`, times `HHMM` or
/// `HH:MM`, empty clears them; message and reply may hold line breaks.
/// `SBX_TR_OK`, `_BAD_FIELD`, `_TEXT`, `_VALUE` (the field unchanged).
///
/// # Safety
/// `value` is null or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_ics213_set(field: u8, value: *const c_char) -> c_int {
    let Some(&l) = Label::ALL.get(usize::from(field)) else {
        return SBX_TR_BAD_FIELD;
    };
    // SAFETY: the caller's string.
    let v = unsafe { bytes(value) };
    let f = ics();
    if let Some(t) = ics_text(f, l) {
        return t.try_set(v).map_or_else(text_err, |()| SBX_TR_OK);
    }
    if let Some(b) = ics_body(f, l) {
        return b.try_set(v).map_or_else(text_err, |()| SBX_TR_OK);
    }
    let v = trim(v);
    match l {
        Label::Subject => f.subject.try_set(v).map_or_else(text_err, |()| SBX_TR_OK),
        Label::Date | Label::ReplyDate => {
            let d = if v.is_empty() { Some(0) } else { ics_date(v) };
            let Some(d) = d else {
                return SBX_TR_VALUE;
            };
            if l == Label::Date {
                f.date = d;
            } else {
                f.reply_date = d;
            }
            SBX_TR_OK
        }
        _ => {
            let t = if v.is_empty() { Some(0) } else { ics_time(v) };
            let Some(t) = t else {
                return SBX_TR_VALUE;
            };
            if l == Label::Time {
                f.time = t;
            } else {
                f.reply_time = t;
            }
            SBX_TR_OK
        }
    }
}

/// Read ICS-213 field `field` into `buf` (`cap` bytes, NUL-terminated):
/// its length, `SBX_TR_BAD_FIELD`, or `SBX_TR_VALUE` if `cap` is too
/// small. Dates as `YYYY-MM-DD`, times `HHMM`, empty when not set.
///
/// # Safety
/// `buf` is null or `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ics213_get(field: u8, buf: *mut c_char, cap: u32) -> c_int {
    let Some(&l) = Label::ALL.get(usize::from(field)) else {
        return SBX_TR_BAD_FIELD;
    };
    let f = ics();
    // SAFETY (all below): the caller's buffer.
    if let Some(t) = ics_text(f, l) {
        return unsafe { give(t.as_bytes(), buf, cap) };
    }
    if let Some(b) = ics_body(f, l) {
        return unsafe { give(b.as_bytes(), buf, cap) };
    }
    match l {
        Label::Subject => unsafe { give(f.subject.as_bytes(), buf, cap) },
        Label::Date | Label::ReplyDate => {
            let d = if l == Label::Date {
                f.date
            } else {
                f.reply_date
            };
            unsafe {
                give_with(buf, cap, |o| {
                    if d != 0 {
                        o.number(d / 10_000, 4);
                        o.bytes(b"-");
                        o.number(d / 100 % 100, 2);
                        o.bytes(b"-");
                        o.number(d % 100, 2);
                    }
                })
            }
        }
        _ => {
            let t = if l == Label::Time {
                f.time
            } else {
                f.reply_time
            };
            let set = if l == Label::Time {
                f.date != 0
            } else {
                f.reply_date != 0
            };
            unsafe {
                give_with(buf, cap, |o| {
                    if set || t != 0 {
                        o.number(u32::from(t), 4);
                    }
                })
            }
        }
    }
}

/// Re-wrap the message (`SBX_ICS_MESSAGE`) or reply (`SBX_ICS_REPLY`) so
/// no line is longer than `width` (40..120), keeping its line breaks.
/// `SBX_TR_OK`, `_BAD_FIELD` (another field), `_TEXT` (does not fit or
/// bad width; unchanged).
#[no_mangle]
pub extern "C" fn sbx_ics213_wrap(field: u8, width: u8) -> c_int {
    let Some(&l) = Label::ALL.get(usize::from(field)) else {
        return SBX_TR_BAD_FIELD;
    };
    let f = ics();
    let Some(b) = ics_body(f, l) else {
        return SBX_TR_BAD_FIELD;
    };
    let mut src = [0u8; MESSAGE_MAX];
    let n = b.len();
    let Some(d) = src.get_mut(..n) else {
        return SBX_TR_TEXT;
    };
    d.copy_from_slice(b.as_bytes());
    ics213_text::wrap_body(src.get(..n).unwrap_or(&[]), width, b)
        .map_or_else(text_err, |()| SBX_TR_OK)
}

fn ics_form_kind(p: Problem) -> u8 {
    match p {
        Problem::Missing => 1,
        Problem::Invalid => 2,
        Problem::ReplyMismatch => 3,
    }
}

/// Write the form in the layout that reads back (Winlink body, BBS
/// message, card): message/reply lines at most `body_width` (40..120),
/// CR LF if `crlf`, NUL-terminated. The length, or -1 (`err`: `field` =
/// block 1..10, `kind` 1 missing, 2 not a real date/time, 3 reply and
/// replied-by do not match, 4 a line longer than `body_width`, 5 a line
/// that reads as an END line), -2 bad width, -3 `cap` too small.
///
/// # Safety
/// `buf` is null or `cap` writable bytes; `err` null or a struct.
#[no_mangle]
pub unsafe extern "C" fn sbx_ics213_build(
    body_width: u8,
    crlf: c_int,
    buf: *mut c_char,
    cap: u32,
    err: *mut SbxTrafficError,
) -> c_int {
    // SAFETY: the caller's buffer.
    let Some(r) = (unsafe { room(buf, cap) }) else {
        return -3;
    };
    let opts = IcsOpts {
        body_width,
        crlf: crlf != 0,
    };
    match ics213_text::build(ics(), opts, r) {
        Ok(n) => {
            // SAFETY: n < cap.
            unsafe { nul(buf, n) };
            n as c_int
        }
        Err(IcsBuildError::Form(fe)) => {
            set_err(err, e(0, fe.block as u8, ics_form_kind(fe.problem)));
            -1
        }
        Err(IcsBuildError::LineTooLong(b)) => {
            set_err(err, e(0, b as u8, 4));
            -1
        }
        Err(IcsBuildError::ReservedLine(b)) => {
            set_err(err, e(0, b as u8, 5));
            -1
        }
        Err(IcsBuildError::Width) => -2,
        Err(IcsBuildError::NoRoom) => -3,
    }
}

/// The screen view of the form: every line at most `width` (40..120),
/// CR LF if `crlf`. Returns as `sbx_ics213_build` (kinds 1..3).
///
/// # Safety
/// As `sbx_ics213_build`.
#[no_mangle]
pub unsafe extern "C" fn sbx_ics213_view(
    width: u8,
    crlf: c_int,
    buf: *mut c_char,
    cap: u32,
    err: *mut SbxTrafficError,
) -> c_int {
    // SAFETY: the caller's buffer.
    let Some(r) = (unsafe { room(buf, cap) }) else {
        return -3;
    };
    let opts = RenderOpts {
        width,
        crlf: crlf != 0,
    };
    match ics().render(opts, r) {
        Ok(n) => {
            // SAFETY: n < cap.
            unsafe { nul(buf, n) };
            n as c_int
        }
        Err(RenderError::Form(fe)) => {
            set_err(err, e(0, fe.block as u8, ics_form_kind(fe.problem)));
            -1
        }
        Err(RenderError::Width) => -2,
        Err(RenderError::NoRoom) => -3,
    }
}

/// Read the layout (`len` bytes; headers before it and notes after it are
/// skipped) into the form. 0, or -1 with `err` (`line`; `kind` 1 no start
/// line, 2 no end, 3 not a LABEL: value line, 4 unknown label, 5 a label
/// twice, 6 value too long, 7 not printable, 8 bad date/time, 9/10/11 the
/// form is incomplete: missing / not a real date or time / reply
/// mismatch, with `field` = block). The form is unchanged on an error.
///
/// # Safety
/// `data` is null or `len` readable bytes; `err` null or a struct.
#[no_mangle]
pub unsafe extern "C" fn sbx_ics213_parse(
    data_: *const u8,
    len: u32,
    err: *mut SbxTrafficError,
) -> c_int {
    // SAFETY: the caller's bytes.
    let src = unsafe { data(data_, len) };
    match ics213_text::parse(src, ics()) {
        Ok(()) => 0,
        Err(pe) => {
            let (field, kind) = match pe.kind {
                IcsKind::NoStart => (0, 1),
                IcsKind::NoEnd => (0, 2),
                IcsKind::NotALabel => (0, 3),
                IcsKind::UnknownLabel => (0, 4),
                IcsKind::Repeated => (0, 5),
                IcsKind::Value(TextError::TooLong) => (0, 6),
                IcsKind::Value(TextError::NotPrintable) => (0, 7),
                IcsKind::BadDateTime => (0, 8),
                IcsKind::Form(fe) => (fe.block as u8, 8 + ics_form_kind(fe.problem)),
            };
            set_err(err, e(pe.line, field, kind));
            -1
        }
    }
}

// ---------------------------------------------------------------- radiogram

/// Radiogram field numbers (C: `SBX_RG_*`).
const RG_SERVICE: u8 = 0;
const RG_NUMBER: u8 = 1;
const RG_PRECEDENCE: u8 = 2;
const RG_HANDLING: u8 = 3;
const RG_STATION: u8 = 4;
const RG_CHECK: u8 = 5;
const RG_PLACE: u8 = 6;
const RG_TIME: u8 = 7;
const RG_DATE: u8 = 8;
const RG_ADDRESS: u8 = 9;
const RG_PHONE: u8 = 10;
const RG_ADDRESS_NOTE: u8 = 11;
const RG_TEXT: u8 = 12;
const RG_SIGNATURE: u8 = 13;
const RG_SIGNATURE_NOTE: u8 = 14;
const RG_RCVD: u8 = 15;
const RG_SENT: u8 = 16;

/// Empty the radiogram.
#[no_mangle]
pub extern "C" fn sbx_rgram_clear() {
    *rg() = Radiogram::EMPTY;
}

fn number(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 9 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(s.iter().fold(0u32, |n, &b| n * 10 + u32::from(b - b'0')))
}

fn upper_into<const N: usize>(t: &mut Text<N>, s: &[u8]) -> c_int {
    let mut b = [0u8; N];
    let Some(d) = b.get_mut(..s.len()) else {
        return SBX_TR_TEXT;
    };
    for (d, c) in d.iter_mut().zip(s) {
        *d = c.to_ascii_uppercase();
    }
    t.try_set(b.get(..s.len()).unwrap_or(&[]))
        .map_or_else(text_err, |()| SBX_TR_OK)
}

fn set_record(rec: &mut Record, v: &[u8]) -> c_int {
    let mut next = Record::EMPTY;
    let mut gs = v.split(|&b| b == b' ').filter(|g| !g.is_empty());
    if let Some(st) = gs.next() {
        let r = upper_into(&mut next.station, st);
        if r != SBX_TR_OK {
            return r;
        }
        let rest = trim(v.get(st.len()..).unwrap_or(&[]));
        if let Err(e) = next.when.try_set(rest) {
            return text_err(e);
        }
    }
    *rec = next;
    SBX_TR_OK
}

/// Set radiogram field `field` (`SBX_RG_*`) from `value` (NUL-terminated,
/// null = empty), written as in the preamble: `SVC` or empty, `207`,
/// `TEST P`, `HXA50 HXC`, `W1AW`, `ARL 12` (or `13/12`), `ANYTOWN RI`,
/// `1830Z` or empty, `DEC 20`; the address as lines separated by LF;
/// `RCVD`/`SENT` as `STATION when`. Letters in the preamble are made
/// capitals. `SBX_TR_OK`, `_BAD_FIELD`, `_TEXT`, `_VALUE` (unchanged).
///
/// # Safety
/// `value` is null or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_rgram_set(field: u8, value: *const c_char) -> c_int {
    // SAFETY: the caller's string.
    let raw = unsafe { bytes(value) };
    let v = trim(raw);
    let r = rg();
    let txt = |res: Result<(), TextError>| res.map_or_else(text_err, |()| SBX_TR_OK);
    match field {
        RG_SERVICE => match v {
            b"" => {
                r.service = false;
                SBX_TR_OK
            }
            s if s.eq_ignore_ascii_case(b"SVC") => {
                r.service = true;
                SBX_TR_OK
            }
            _ => SBX_TR_VALUE,
        },
        RG_NUMBER => match number(v) {
            Some(n) if (1..=radiogram::NUMBER_MAX).contains(&n) => {
                r.number = n;
                SBX_TR_OK
            }
            _ => SBX_TR_VALUE,
        },
        RG_PRECEDENCE => {
            let mut gs = radiogram::groups(v);
            let (mut a, b) = (gs.next(), gs.next());
            let test = a.is_some_and(|g| g.eq_ignore_ascii_case(b"TEST")) && b.is_some();
            if test {
                a = b;
            } else if b.is_some() {
                return SBX_TR_VALUE;
            }
            if gs.next().is_some() {
                return SBX_TR_VALUE;
            }
            match a.and_then(Precedence::parse) {
                Some(p) => {
                    r.precedence = p;
                    r.test = test;
                    SBX_TR_OK
                }
                None => SBX_TR_VALUE,
            }
        }
        RG_HANDLING => match Handling::parse(v) {
            Some(h) => {
                r.handling = h;
                SBX_TR_OK
            }
            None => SBX_TR_VALUE,
        },
        RG_STATION => upper_into(&mut r.station, v),
        RG_CHECK => match Check::parse(v) {
            Some(c) => {
                r.check = c;
                SBX_TR_OK
            }
            None => SBX_TR_VALUE,
        },
        RG_PLACE => upper_into(&mut r.place, v),
        RG_TIME => {
            if v.is_empty() {
                r.time = None;
                r.zone = Text::new();
                return SBX_TR_OK;
            }
            let Some((t, z)) = time_token(v) else {
                return SBX_TR_VALUE;
            };
            let mut zone = Text::new();
            let res = upper_into(&mut zone, z);
            if res == SBX_TR_OK {
                r.time = Some(t);
                r.zone = zone;
            }
            res
        }
        RG_DATE => match rg_date(v) {
            Some((m, d)) => {
                r.month = m;
                r.day = d;
                SBX_TR_OK
            }
            None => SBX_TR_VALUE,
        },
        RG_ADDRESS => {
            let mut lines = radiogram::Lines::EMPTY;
            for l in raw.split(|&b| b == b'\n') {
                let l = trim(l.strip_suffix(b"\r").unwrap_or(l));
                if l.is_empty() {
                    continue;
                }
                if !lines.push(l) {
                    return SBX_TR_TEXT;
                }
            }
            r.address = lines;
            SBX_TR_OK
        }
        RG_PHONE => txt(r.phone.try_set(v)),
        RG_ADDRESS_NOTE => txt(r.address_note.try_set(v)),
        RG_TEXT => txt(r.set_text(v, false)),
        RG_SIGNATURE => txt(r.signature.try_set(v)),
        RG_SIGNATURE_NOTE => txt(r.signature_note.try_set(v)),
        RG_RCVD => set_record(&mut r.received, v),
        RG_SENT => set_record(&mut r.sent, v),
        _ => SBX_TR_BAD_FIELD,
    }
}

/// Read radiogram field `field` into `buf` (NUL-terminated) in the same
/// form `sbx_rgram_set` takes: the length, `SBX_TR_BAD_FIELD`, or
/// `SBX_TR_VALUE` if `cap` is too small. Unset fields read empty.
///
/// # Safety
/// `buf` is null or `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_rgram_get(field: u8, buf: *mut c_char, cap: u32) -> c_int {
    let r = rg();
    // SAFETY (every call below): the caller's buffer.
    unsafe {
        match field {
            RG_SERVICE => give(if r.service { b"SVC" } else { b"" }, buf, cap),
            RG_NUMBER => give_with(buf, cap, |o| {
                if r.number > 0 {
                    o.number(r.number, 1);
                }
            }),
            RG_PRECEDENCE => give_with(buf, cap, |o| {
                if r.test {
                    o.bytes(b"TEST ");
                }
                o.bytes(r.precedence.text());
            }),
            RG_HANDLING => give_with(buf, cap, |o| r.handling.write(o)),
            RG_STATION => give(r.station.as_bytes(), buf, cap),
            RG_CHECK => give_with(buf, cap, |o| r.check.write(o)),
            RG_PLACE => give(r.place.as_bytes(), buf, cap),
            RG_TIME => give_with(buf, cap, |o| {
                if let Some(t) = r.time {
                    o.number(u32::from(t), 4);
                    o.bytes(r.zone.as_bytes());
                }
            }),
            RG_DATE => give_with(buf, cap, |o| write_date(r.month, r.day, o)),
            RG_ADDRESS => give_with(buf, cap, |o| {
                for (i, l) in r.address.as_slice().iter().enumerate() {
                    if i > 0 {
                        o.bytes(b"\n");
                    }
                    o.bytes(l.as_bytes());
                }
            }),
            RG_PHONE => give(r.phone.as_bytes(), buf, cap),
            RG_ADDRESS_NOTE => give(r.address_note.as_bytes(), buf, cap),
            RG_TEXT => give(r.text.as_bytes(), buf, cap),
            RG_SIGNATURE => give(r.signature.as_bytes(), buf, cap),
            RG_SIGNATURE_NOTE => give(r.signature_note.as_bytes(), buf, cap),
            RG_RCVD | RG_SENT => {
                let rec = if field == RG_RCVD {
                    &r.received
                } else {
                    &r.sent
                };
                give_with(buf, cap, |o| {
                    o.bytes(rec.station.as_bytes());
                    if !rec.when.is_empty() {
                        o.bytes(b" ");
                        o.bytes(rec.when.as_bytes());
                    }
                })
            }
            _ => SBX_TR_BAD_FIELD,
        }
    }
}

/// Set the check from the text (as the originating station does).
#[no_mangle]
pub extern "C" fn sbx_rgram_set_check() {
    let r = rg();
    r.check = Check::of(r.text.as_bytes());
}

/// The soft problems of the radiogram now (`SBX_RG_W_*` bits).
#[no_mangle]
pub extern "C" fn sbx_rgram_warnings() -> u16 {
    rg().warnings().0
}

/// Groups in `len` bytes of radiogram text (the check, without ARL);
/// sets `*arl` (may be null) to 1 if the text holds an ARL group.
///
/// # Safety
/// `text` is null or `len` readable bytes; `arl` null or a byte.
#[no_mangle]
pub unsafe extern "C" fn sbx_rgram_count(text: *const u8, len: u32, arl: *mut u8) -> u32 {
    // SAFETY: the caller's bytes.
    let t = unsafe { data(text, len) };
    if !arl.is_null() {
        // SAFETY: checked non-null.
        unsafe { arl.write(u8::from(radiogram::has_arl(t))) };
    }
    u32::from(radiogram::count_groups(t))
}

fn rg_field(f: Field) -> u8 {
    f as u8 + 1
}

fn rg_build_err(err: *mut SbxTrafficError, be: RgBuildError) -> c_int {
    match be {
        RgBuildError::Field(f) => {
            set_err(err, e(0, rg_field(f), 1));
            -1
        }
        RgBuildError::Opts => -2,
        RgBuildError::NoRoom => -3,
    }
}

/// Write the radiogram (`NR ... BT ... BT ... AR`) with `groups_per_line`
/// (5 or 10) text groups a line, CR LF if `crlf`, `NR` before the number
/// if `nr`. The length, or -1 (`err.field` = the field `SBX_RG_F_*` that
/// cannot be written, `kind` 1), -2 bad options, -3 `cap` too small. A
/// wrong check is written as it is (see `sbx_rgram_warnings`).
///
/// # Safety
/// `buf` is null or `cap` writable bytes; `err` null or a struct.
#[no_mangle]
pub unsafe extern "C" fn sbx_rgram_build(
    groups_per_line: u8,
    crlf: c_int,
    nr: c_int,
    buf: *mut c_char,
    cap: u32,
    err: *mut SbxTrafficError,
) -> c_int {
    // SAFETY: the caller's buffer.
    let Some(out) = (unsafe { room(buf, cap) }) else {
        return -3;
    };
    let opts = RgOpts {
        groups_per_line,
        crlf: crlf != 0,
        nr: nr != 0,
    };
    match radiogram::build(rg(), opts, out) {
        Ok(n) => {
            // SAFETY: n < cap.
            unsafe { nul(buf, n) };
            n as c_int
        }
        Err(be) => rg_build_err(err, be),
    }
}

/// The screen view: the layout wrapped to `width` (20..120) characters,
/// LF line ends. Returns as `sbx_rgram_build` (-2 bad width).
///
/// # Safety
/// As `sbx_rgram_build`.
#[no_mangle]
pub unsafe extern "C" fn sbx_rgram_view(
    width: u8,
    buf: *mut c_char,
    cap: u32,
    err: *mut SbxTrafficError,
) -> c_int {
    // SAFETY: the caller's buffer.
    let Some(out) = (unsafe { room(buf, cap) }) else {
        return -3;
    };
    match radiogram::view(rg(), width, out) {
        Ok(n) => {
            // SAFETY: n < cap.
            unsafe { nul(buf, n) };
            n as c_int
        }
        Err(be) => rg_build_err(err, be),
    }
}

/// Read a radiogram (`len` bytes; a header before the preamble is
/// skipped). The `SBX_RG_W_*` warnings (0 or more bits, ≥ 0), or -1 with
/// `err` (`line`; `kind` 1 no preamble, 2 a preamble part (`field`), 3
/// precedence, 4 check, 5 ended early (`field`: address, text or
/// signature), 6 a line out of place, 7 too long, 8 not printable, 9 a
/// field not valid (`field`)). Unchanged on an error.
///
/// # Safety
/// `data` is null or `len` readable bytes; `err` null or a struct.
#[no_mangle]
pub unsafe extern "C" fn sbx_rgram_parse(
    data_: *const u8,
    len: u32,
    err: *mut SbxTrafficError,
) -> c_int {
    // SAFETY: the caller's bytes.
    let src = unsafe { data(data_, len) };
    match radiogram::parse(src, rg()) {
        Ok(w) => c_int::from(w.0),
        Err(pe) => {
            let (field, kind) = match pe.kind {
                RgKind::NoPreamble => (0, 1),
                RgKind::Preamble(f) => (rg_field(f), 2),
                RgKind::Precedence => (0, 3),
                RgKind::Check => (0, 4),
                RgKind::Missing(f) => (rg_field(f), 5),
                RgKind::Unexpected => (0, 6),
                RgKind::Value(TextError::TooLong) => (0, 7),
                RgKind::Value(TextError::NotPrintable) => (0, 8),
                RgKind::Field(f) => (rg_field(f), 9),
            };
            set_err(err, e(pe.line, field, kind));
            -1
        }
    }
}

/// Turn `len` bytes of plain text into radiogram text in `out` (`cap`
/// bytes, NUL-terminated): capitals, periods to X, decimal points to R,
/// punctuation spelled out (commas too if `spell_commas`) or dropped.
/// The length, or -3 `cap` too small. `report` (may be null) says what
/// changed.
///
/// # Safety
/// `src` is null or `len` readable bytes; `out` null or `cap` writable
/// bytes; `report` null or a struct.
#[no_mangle]
pub unsafe extern "C" fn sbx_rgram_convert(
    src: *const u8,
    len: u32,
    spell_commas: c_int,
    out: *mut c_char,
    cap: u32,
    report: *mut SbxRgramReport,
) -> c_int {
    // SAFETY: the caller's buffers.
    let s = unsafe { data(src, len) };
    let Some(o) = (unsafe { room(out, cap) }) else {
        return -3;
    };
    let opts = Options {
        spell_commas: spell_commas != 0,
    };
    let Some((n, rep)) = rgconvert::to_radiogram_text(s, opts, o) else {
        return -3;
    };
    // SAFETY: n < cap.
    unsafe { nul(out, n) };
    if !report.is_null() {
        // SAFETY: checked non-null.
        unsafe {
            report.write(SbxRgramReport {
                periods: rep.periods,
                decimals: rep.decimals,
                spelled: rep.spelled,
                dropped: rep.dropped,
                trailing_x: u8::from(rep.trailing_x),
                reserved: [0; 3],
            })
        };
    }
    n as c_int
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn header_numbers_match() {
        let h = include_str!("../include/shackbox_traffic.h");
        let has = |name: &str, v: i64| {
            let line = format!("#define {name} ");
            let found = h
                .lines()
                .find(|l| l.starts_with(&line))
                .and_then(|l| l[line.len()..].split_whitespace().next())
                .and_then(|n| n.trim_matches(|c| c == '(' || c == ')').parse::<i64>().ok());
            assert_eq!(found, Some(v), "{name}");
        };
        for (i, l) in Label::ALL.iter().enumerate() {
            let name = match l {
                Label::Incident => "SBX_ICS_INCIDENT",
                Label::ToName => "SBX_ICS_TO_NAME",
                Label::ToPosition => "SBX_ICS_TO_POSITION",
                Label::FromName => "SBX_ICS_FROM_NAME",
                Label::FromPosition => "SBX_ICS_FROM_POSITION",
                Label::Subject => "SBX_ICS_SUBJECT",
                Label::Date => "SBX_ICS_DATE",
                Label::Time => "SBX_ICS_TIME",
                Label::Message => "SBX_ICS_MESSAGE",
                Label::ApprovedName => "SBX_ICS_APPROVED_NAME",
                Label::ApprovedPosition => "SBX_ICS_APPROVED_POSITION",
                Label::ApprovedSignature => "SBX_ICS_APPROVED_SIGNATURE",
                Label::Reply => "SBX_ICS_REPLY",
                Label::RepliedName => "SBX_ICS_REPLIED_NAME",
                Label::RepliedPosition => "SBX_ICS_REPLIED_POSITION",
                Label::RepliedSignature => "SBX_ICS_REPLIED_SIGNATURE",
                Label::ReplyDate => "SBX_ICS_REPLY_DATE",
                Label::ReplyTime => "SBX_ICS_REPLY_TIME",
            };
            has(name, i as i64);
        }
        for (name, v) in [
            ("SBX_RG_SERVICE", RG_SERVICE),
            ("SBX_RG_NUMBER", RG_NUMBER),
            ("SBX_RG_PRECEDENCE", RG_PRECEDENCE),
            ("SBX_RG_HANDLING", RG_HANDLING),
            ("SBX_RG_STATION", RG_STATION),
            ("SBX_RG_CHECK", RG_CHECK),
            ("SBX_RG_PLACE", RG_PLACE),
            ("SBX_RG_TIME", RG_TIME),
            ("SBX_RG_DATE", RG_DATE),
            ("SBX_RG_ADDRESS", RG_ADDRESS),
            ("SBX_RG_PHONE", RG_PHONE),
            ("SBX_RG_ADDRESS_NOTE", RG_ADDRESS_NOTE),
            ("SBX_RG_TEXT", RG_TEXT),
            ("SBX_RG_SIGNATURE", RG_SIGNATURE),
            ("SBX_RG_SIGNATURE_NOTE", RG_SIGNATURE_NOTE),
            ("SBX_RG_RCVD", RG_RCVD),
            ("SBX_RG_SENT", RG_SENT),
        ] {
            has(name, i64::from(v));
        }
        for (name, f) in [
            ("SBX_RG_F_NUMBER", Field::Number),
            ("SBX_RG_F_HANDLING", Field::Handling),
            ("SBX_RG_F_STATION", Field::Station),
            ("SBX_RG_F_PLACE", Field::Place),
            ("SBX_RG_F_TIME", Field::Time),
            ("SBX_RG_F_DATE", Field::Date),
            ("SBX_RG_F_ADDRESS", Field::Address),
            ("SBX_RG_F_PHONE", Field::Phone),
            ("SBX_RG_F_ADDRESS_NOTE", Field::AddressNote),
            ("SBX_RG_F_TEXT", Field::Text),
            ("SBX_RG_F_SIGNATURE", Field::Signature),
            ("SBX_RG_F_SIGNATURE_NOTE", Field::SignatureNote),
            ("SBX_RG_F_RECORDS", Field::Records),
        ] {
            has(name, i64::from(rg_field(f)));
        }
        use emergency::radiogram::Warnings as W;
        for (name, v) in [
            ("SBX_RG_W_CHECK_MISMATCH", W::CHECK_MISMATCH),
            ("SBX_RG_W_ARL_MISSING", W::ARL_MISSING),
            ("SBX_RG_W_ARL_EXTRA", W::ARL_EXTRA),
            ("SBX_RG_W_ENDS_WITH_X", W::ENDS_WITH_X),
            ("SBX_RG_W_TEXT_CHARS", W::TEXT_CHARS),
            ("SBX_RG_W_LONG_TEXT", W::LONG_TEXT),
            ("SBX_RG_W_TEST_NOT_IN_TEXT", W::TEST_NOT_IN_TEXT),
            ("SBX_RG_W_NO_AR", W::NO_AR),
        ] {
            has(name, i64::from(v));
        }
        for (name, v) in [
            ("SBX_TR_OK", SBX_TR_OK),
            ("SBX_TR_BAD_FIELD", SBX_TR_BAD_FIELD),
            ("SBX_TR_TEXT", SBX_TR_TEXT),
            ("SBX_TR_VALUE", SBX_TR_VALUE),
        ] {
            has(name, i64::from(v));
        }
    }

    #[test]
    fn every_function_is_in_the_header_and_nothing_transmits() {
        let src = include_str!("traffic_if.rs");
        let h = include_str!("../include/shackbox_traffic.h");
        let mut n = 0;
        for l in src.lines() {
            let Some(rest) = l.split("extern \"C\" fn ").nth(1) else {
                continue;
            };
            let name = rest.split('(').next().unwrap_or("");
            assert!(h.contains(&format!("{name}(")), "{name} not in the header");
            for bad in ["tx", "transmit", "ptt", "key", "send"] {
                assert!(!name.contains(bad), "{name}");
            }
            n += 1;
        }
        assert!(n >= 15);
    }
}
