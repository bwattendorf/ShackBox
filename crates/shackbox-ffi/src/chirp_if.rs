//! C interface for the CHIRP CSV import (see `include/shackbox_chirp.h`,
//! the `chirp` crate and docs/cloud/chirp-import.md). Every byte of state
//! is the caller's: a work area (`sbx_chirp_work_size`, about 1.3 kB, from
//! the heap while MEMORY > CHIRP is open), and for a whole-file convert
//! the channel, report and text buffers. No static state. Integers and
//! pointers only; one task. Nothing here transmits or changes a transmit
//! setting.

use chirp::bands::{stock_coverage, Bands, Region};
use chirp::{
    convert, parse_ext_line, write_ext_line, write_memory_line, ChanStore, Channel, ConvertError,
    Duplex, Header, Mode, Options, Reader, Report, ReportSink, Row, Skip, Sq, Why, COMMENT_LEN,
    NAME_LEN,
};
use core::ffi::{c_char, c_int, c_void};

use crate::work;

/// The receiver's coverage: 1 if it can tune `hz`.
pub type CanTune = Option<unsafe extern "C" fn(hz: u32) -> c_int>;

/// C: `sbx_chirp_opts`.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct SbxChirpOpts {
    /// SBX_CHIRP_REGION_US (0) or _JP (1): tx_guard's region.
    pub region: i32,
    /// The radio's stock plan 0..4, or -1 when not known.
    pub stock_plan: i32,
    /// NULL: the stock IC-705's coverage.
    pub can_tune: CanTune,
}

/// C: `sbx_chirp_chan`.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SbxChirpChan {
    pub rx_hz: u32,
    /// 0 for duplex off.
    pub tx_hz: u32,
    /// The shift for + and -, the transmit frequency for split, else 0.
    pub offset_hz: u32,
    /// CTCSS in tenths of a hertz when the matching *_sq is TONE.
    pub tx_tone_dhz: u16,
    pub rx_tone_dhz: u16,
    /// DCS code (9 bits, 023 octal is 19) when the matching *_sq is DCS.
    pub tx_dcs: u16,
    pub rx_dcs: u16,
    /// 1..100.
    pub ch: u8,
    /// RADIO_*.
    pub mode: u8,
    /// SBX_CHIRP_DUPLEX_*.
    pub duplex: u8,
    /// SBX_CHIRP_SKIP_*.
    pub skip: u8,
    /// SBX_CHIRP_SQ_*.
    pub tx_sq: u8,
    pub rx_sq: u8,
    pub tx_dcs_inv: u8,
    pub rx_dcs_inv: u8,
    pub narrow: u8,
    /// 0, or SBX_CHIRP_WHY_* 1..4: the channel is receive-only.
    pub rx_only: u8,
    /// SBX_CHIRP_DROP_*.
    pub drops: u8,
    /// NUL-terminated.
    pub name: [u8; NAME_LEN + 1],
    pub comment: [u8; COMMENT_LEN + 1],
    /// UR, RPT1, RPT2 of a DV channel, 8 characters and a NUL; "" not set.
    pub route: [[u8; 9]; 3],
}

/// C: `sbx_chirp_report`.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxChirpReport {
    pub line: u32,
    /// 1..100, 0 when Location was bad.
    pub ch: u8,
    /// SBX_CHIRP_IMPORTED / _RX_ONLY / _SKIPPED.
    pub outcome: u8,
    /// SBX_CHIRP_WHY_*.
    pub why: u8,
    pub pad: u8,
}

/// C: `sbx_chirp_summary`.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxChirpSummary {
    pub rows: u32,
    pub imported: u32,
    pub rx_only: u32,
    pub skipped: u32,
    pub reports_lost: u32,
    pub mem_len: u32,
    pub ext_len: u32,
}

pub const SBX_CHIRP_SQ_NONE: u8 = 0;
pub const SBX_CHIRP_SQ_TONE: u8 = 1;
pub const SBX_CHIRP_SQ_DCS: u8 = 2;

/// A work area not set up by `sbx_chirp_init_in` (or done).
pub const SBX_CHIRP_BAD_WORK: c_int = -9;
/// `sbx_chirp_init_in`: region or stock plan out of range.
pub const SBX_CHIRP_BAD_OPTS: c_int = -3;
pub const SBX_CHIRP_E_EMPTY: c_int = -4;
pub const SBX_CHIRP_E_NOTCHIRP: c_int = -5;
pub const SBX_CHIRP_E_MEM_SMALL: c_int = -6;
pub const SBX_CHIRP_E_EXT_SMALL: c_int = -7;
pub const SBX_CHIRP_E_ARGS: c_int = -8;

const TAG: u32 = 0x4348_5250; // "CHRP"

struct St {
    rd: Reader,
    can_tune: CanTune,
}

fn covers(cb: CanTune) -> impl Fn(u32) -> bool {
    move |hz| match cb {
        // SAFETY: the caller gave a function of this type in sbx_chirp_opts.
        Some(f) => (unsafe { f(hz) }) != 0,
        None => stock_coverage(hz),
    }
}

fn sq_out(s: Sq) -> (u8, u16, u16, u8) {
    match s {
        Sq::None => (SBX_CHIRP_SQ_NONE, 0, 0, 0),
        Sq::Tone(t) => (SBX_CHIRP_SQ_TONE, t, 0, 0),
        Sq::Dcs { code, inverted } => (SBX_CHIRP_SQ_DCS, 0, code, u8::from(inverted)),
    }
}

fn sq_in(kind: u8, tone: u16, dcs: u16, inv: u8) -> Option<Sq> {
    match kind {
        SBX_CHIRP_SQ_NONE => Some(Sq::None),
        SBX_CHIRP_SQ_TONE => tonesq_tone(tone).then_some(Sq::Tone(tone)),
        SBX_CHIRP_SQ_DCS => tonesq::tables::dcs_is_standard(dcs).then_some(Sq::Dcs {
            code: dcs,
            inverted: inv != 0,
        }),
        _ => None,
    }
}

fn tonesq_tone(dhz: u16) -> bool {
    tonesq::tables::ctcss_index(dhz).is_some()
}

fn text<const N: usize>(s: &[u8]) -> [u8; N] {
    let mut out = [0u8; N];
    for (d, b) in out.iter_mut().zip(s.iter().take(N.saturating_sub(1))) {
        *d = *b;
    }
    out
}

impl From<&Channel> for SbxChirpChan {
    fn from(c: &Channel) -> Self {
        let (tx_sq, tx_tone_dhz, tx_dcs, tx_dcs_inv) = sq_out(c.tx_sq);
        let (rx_sq, rx_tone_dhz, rx_dcs, rx_dcs_inv) = sq_out(c.rx_sq);
        SbxChirpChan {
            rx_hz: c.rx_hz,
            tx_hz: c.tx_hz,
            offset_hz: c.offset_hz,
            tx_tone_dhz,
            rx_tone_dhz,
            tx_dcs,
            rx_dcs,
            ch: c.ch,
            mode: c.mode as u8,
            duplex: c.duplex as u8,
            skip: c.skip as u8,
            tx_sq,
            rx_sq,
            tx_dcs_inv,
            rx_dcs_inv,
            narrow: u8::from(c.narrow),
            rx_only: c.rx_only as u8,
            drops: c.drops,
            name: text(c.name()),
            comment: text(c.comment()),
            route: c.route.map(|v| text(&v)),
        }
    }
}

fn cstr_bytes(b: &[u8]) -> &[u8] {
    let n = b.iter().position(|&c| c == 0).unwrap_or(b.len());
    b.get(..n).unwrap_or(&[])
}

/// Back to the crate's channel; `None` for a value out of range.
fn chan_in(s: &SbxChirpChan) -> Option<Channel> {
    let rx_only = Why::from_code(s.rx_only).filter(|w| *w == Why::None || w.is_rx_only())?;
    let mut c = Channel {
        ch: s.ch,
        rx_hz: s.rx_hz,
        tx_hz: s.tx_hz,
        duplex: Duplex::from_code(s.duplex)?,
        offset_hz: s.offset_hz,
        mode: Mode::from_code(s.mode)?,
        narrow: s.narrow != 0,
        tx_sq: sq_in(s.tx_sq, s.tx_tone_dhz, s.tx_dcs, s.tx_dcs_inv)?,
        rx_sq: sq_in(s.rx_sq, s.rx_tone_dhz, s.rx_dcs, s.rx_dcs_inv)?,
        skip: Skip::from_code(s.skip)?,
        rx_only,
        drops: s.drops,
        ..Channel::EMPTY
    };
    let name = cstr_bytes(&s.name);
    let comment = cstr_bytes(&s.comment);
    c.name_len = name.len().min(NAME_LEN) as u8;
    c.comment_len = comment.len().min(COMMENT_LEN) as u8;
    for (d, b) in c.name.iter_mut().zip(name) {
        *d = if (b' '..=b'~').contains(b) && *b != b',' {
            *b
        } else {
            b' '
        };
    }
    for (d, v) in c.route.iter_mut().zip(&s.route) {
        for (d, &b) in d.iter_mut().zip(cstr_bytes(v)) {
            *d = if b == b',' || !(b' '..=b'~').contains(&b) {
                b' '
            } else {
                b
            };
        }
    }
    for (d, b) in c.comment.iter_mut().zip(comment) {
        *d = if (b' '..=b'~').contains(b) && *b != b',' {
            *b
        } else {
            b' '
        };
    }
    Some(c)
}

fn report_out(r: &Report) -> SbxChirpReport {
    SbxChirpReport {
        line: r.line,
        ch: r.ch,
        outcome: r.outcome as u8,
        why: r.why as u8,
        pad: 0,
    }
}

/// The caller's channel records.
struct Chans<'a>(&'a mut [SbxChirpChan]);

impl ChanStore for Chans<'_> {
    fn put(&mut self, i: usize, c: &Channel) -> bool {
        self.0
            .get_mut(i)
            .map(|s| *s = SbxChirpChan::from(c))
            .is_some()
    }
    fn get(&self, i: usize) -> Option<Channel> {
        self.0.get(i).and_then(chan_in)
    }
    fn sort(&mut self, n: usize) {
        if let Some(s) = self.0.get_mut(..n) {
            chirp::sort_small(s, |c| c.ch);
        }
    }
}

struct Reps<'a>(&'a mut [SbxChirpReport]);

impl ReportSink for Reps<'_> {
    fn put(&mut self, i: usize, r: &Report) -> bool {
        self.0.get_mut(i).map(|s| *s = report_out(r)).is_some()
    }
}

/// # Safety
/// `w` is null or an area given to `sbx_chirp_init_in`; one task.
unsafe fn st<'a>(w: *mut c_void) -> Option<&'a mut St> {
    // SAFETY: as the caller promises.
    unsafe { work::get::<St>(w, TAG) }
}

/// Bytes `sbx_chirp_init_in` needs.
#[no_mangle]
pub extern "C" fn sbx_chirp_work_size() -> u32 {
    work::size::<St>()
}

fn options(o: &SbxChirpOpts) -> Option<Options> {
    let region = match o.region {
        0 => Region::Us,
        1 => Region::Jp,
        _ => return None,
    };
    let bands = match o.stock_plan {
        -1 => Bands::new(region),
        n => Bands::with_plan(region, u8::try_from(n).ok()?)?,
    };
    Some(Options { bands })
}

/// Set up a reader in `mem` (`len` bytes, any alignment) with `o` (NULL:
/// US, no stock plan, stock coverage). 0; -1 `mem` null, -2 too small,
/// SBX_CHIRP_BAD_OPTS (nothing written).
///
/// # Safety
/// `mem` is null or `len` writable bytes; `o` null or a valid struct.
#[no_mangle]
pub unsafe extern "C" fn sbx_chirp_init_in(
    mem: *mut c_void,
    len: u32,
    o: *const SbxChirpOpts,
) -> c_int {
    // SAFETY: as the caller promises.
    let o = unsafe { o.as_ref() }.copied().unwrap_or(SbxChirpOpts {
        region: 0,
        stock_plan: -1,
        can_tune: None,
    });
    let Some(opts) = options(&o) else {
        return SBX_CHIRP_BAD_OPTS;
    };
    // SAFETY: as the caller promises; the state is built in place.
    unsafe {
        work::place::<St>(mem, len, TAG, |p| {
            p.write(St {
                rd: Reader::new(opts),
                can_tune: o.can_tune,
            });
        })
    }
}

/// Mark the area unused.
///
/// # Safety
/// As for `sbx_chirp_init_in`'s area.
#[no_mangle]
pub unsafe extern "C" fn sbx_chirp_work_done(w: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<St>(w, TAG) }
}

fn row_out(r: &Row, rep: *mut SbxChirpReport, chan: *mut SbxChirpChan) {
    // SAFETY: the caller's pointers (sbx_chirp_feed_in / _end_in), null or valid.
    if let Some(p) = unsafe { rep.as_mut() } {
        *p = report_out(&r.report);
    }
    // SAFETY: as above.
    if let Some(p) = unsafe { chan.as_mut() } {
        if let Some(c) = &r.chan {
            *p = SbxChirpChan::from(c);
        }
    }
}

/// Feed `n` bytes of the file. Stops after a row ends: 1 and that row's
/// report (and its channel, unless skipped) written, *`used` the bytes
/// taken; 0 all `n` taken and no row ended. SBX_CHIRP_BAD_WORK.
///
/// # Safety
/// `w` as for `sbx_chirp_init_in`; `p` `n` readable bytes; `used`, `rep`,
/// `chan` null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_chirp_feed_in(
    w: *mut c_void,
    p: *const u8,
    n: u32,
    used: *mut u32,
    rep: *mut SbxChirpReport,
    chan: *mut SbxChirpChan,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { st(w) }) else {
        return SBX_CHIRP_BAD_WORK;
    };
    let bytes: &[u8] = if p.is_null() || n == 0 {
        &[]
    } else {
        // SAFETY: as the caller promises.
        unsafe { core::slice::from_raw_parts(p, n as usize) }
    };
    let (u, row) = s.rd.feed(bytes, &covers(s.can_tune));
    // SAFETY: as the caller promises.
    if let Some(x) = unsafe { used.as_mut() } {
        *x = u as u32;
    }
    match row {
        Some(r) => {
            row_out(&r, rep, chan);
            1
        }
        None => 0,
    }
}

/// The file has ended: 1 and a last row (call again), or 0 done.
///
/// # Safety
/// As for `sbx_chirp_feed_in`.
#[no_mangle]
pub unsafe extern "C" fn sbx_chirp_end_in(
    w: *mut c_void,
    rep: *mut SbxChirpReport,
    chan: *mut SbxChirpChan,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { st(w) }) else {
        return SBX_CHIRP_BAD_WORK;
    };
    match s.rd.end(&covers(s.can_tune)) {
        Some(r) => {
            row_out(&r, rep, chan);
            1
        }
        None => 0,
    }
}

/// SBX_CHIRP_H_PENDING 0, _OK 1, _NOTCHIRP 2, _EMPTY 3; SBX_CHIRP_BAD_WORK.
///
/// # Safety
/// As for `sbx_chirp_feed_in`.
#[no_mangle]
pub unsafe extern "C" fn sbx_chirp_header_in(w: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    match unsafe { st(w) }.map(|s| s.rd.header()) {
        Some(Header::Pending) => 0,
        Some(Header::Ok) => 1,
        Some(Header::NotChirp) => 2,
        Some(Header::Empty) => 3,
        None => SBX_CHIRP_BAD_WORK,
    }
}

/// Start the area's reader on a new file (same options).
///
/// # Safety
/// As for `sbx_chirp_feed_in`.
#[no_mangle]
pub unsafe extern "C" fn sbx_chirp_reset_in(w: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    match unsafe { st(w) } {
        Some(s) => {
            s.rd.reset();
            0
        }
        None => SBX_CHIRP_BAD_WORK,
    }
}

/// A whole file in memory (`csv`, `len` bytes) to MEMORY.CSV (`mem`,
/// `mem_size`) and MEMEXT.CSV (`ext`, `ext_size`); neither text is
/// NUL-terminated, their lengths are in *`sum`. Channels go to `chans`
/// (`max_chans`, sorted by channel; rows past it are skipped as
/// SBX_CHIRP_WHY_FULL), a report per data row to `reps` (`max_reps`; more
/// counted in sum->reports_lost). The reports written (>= 0), or
/// SBX_CHIRP_E_* / SBX_CHIRP_BAD_WORK.
///
/// # Safety
/// `w` as for `sbx_chirp_feed_in`; every pointer null (with its size 0) or
/// valid for its size.
#[no_mangle]
pub unsafe extern "C" fn sbx_chirp_convert_in(
    w: *mut c_void,
    csv: *const u8,
    len: u32,
    chans: *mut SbxChirpChan,
    max_chans: u32,
    reps: *mut SbxChirpReport,
    max_reps: u32,
    mem: *mut c_char,
    mem_size: u32,
    ext: *mut c_char,
    ext_size: u32,
    sum: *mut SbxChirpSummary,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { st(w) }) else {
        return SBX_CHIRP_BAD_WORK;
    };
    if (csv.is_null() && len != 0)
        || (chans.is_null() && max_chans != 0)
        || (reps.is_null() && max_reps != 0)
        || (mem.is_null() && mem_size != 0)
        || (ext.is_null() && ext_size != 0)
    {
        return SBX_CHIRP_E_ARGS;
    }
    // SAFETY (each): non-null with its size, as the caller promises.
    let csv: &[u8] = if len == 0 {
        &[]
    } else {
        unsafe { core::slice::from_raw_parts(csv, len as usize) }
    };
    let chans: &mut [SbxChirpChan] = if max_chans == 0 {
        &mut []
    } else {
        unsafe { core::slice::from_raw_parts_mut(chans, max_chans as usize) }
    };
    let reps: &mut [SbxChirpReport] = if max_reps == 0 {
        &mut []
    } else {
        unsafe { core::slice::from_raw_parts_mut(reps, max_reps as usize) }
    };
    let mem: &mut [u8] = if mem_size == 0 {
        &mut []
    } else {
        unsafe { core::slice::from_raw_parts_mut(mem.cast(), mem_size as usize) }
    };
    let ext: &mut [u8] = if ext_size == 0 {
        &mut []
    } else {
        unsafe { core::slice::from_raw_parts_mut(ext.cast(), ext_size as usize) }
    };
    let cover = covers(s.can_tune);
    let r = convert(
        &mut s.rd,
        csv,
        &cover,
        &mut Chans(chans),
        &mut Reps(reps),
        mem,
        ext,
    );
    match r {
        Ok((m, n)) => {
            // SAFETY: as the caller promises.
            if let Some(p) = unsafe { sum.as_mut() } {
                *p = SbxChirpSummary {
                    rows: m.rows,
                    imported: m.imported,
                    rx_only: m.rx_only,
                    skipped: m.skipped,
                    reports_lost: m.reports_lost,
                    mem_len: m.mem_len,
                    ext_len: m.ext_len,
                };
            }
            n as c_int
        }
        Err(ConvertError::Empty) => SBX_CHIRP_E_EMPTY,
        Err(ConvertError::NotChirp) => SBX_CHIRP_E_NOTCHIRP,
        Err(ConvertError::MemSmall) => SBX_CHIRP_E_MEM_SMALL,
        Err(ConvertError::ExtSmall) => SBX_CHIRP_E_EXT_SMALL,
    }
}

fn line_out(
    c: *const SbxChirpChan,
    out: *mut c_char,
    size: u32,
    f: fn(&Channel, &mut [u8]) -> Option<usize>,
) -> c_int {
    // SAFETY: the caller's pointer, null or valid.
    let Some(c) = unsafe { c.as_ref() }.and_then(chan_in) else {
        return -1;
    };
    if out.is_null() || size == 0 {
        return -1;
    }
    // SAFETY: `size` writable bytes, as the caller promises.
    let out = unsafe { core::slice::from_raw_parts_mut(out.cast::<u8>(), size as usize) };
    let room = out.len() - 1;
    match out.get_mut(..room).and_then(|o| f(&c, o)) {
        Some(n) => {
            if let Some(z) = out.get_mut(n) {
                *z = 0;
            }
            n as c_int
        }
        None => -1,
    }
}

/// Channel `c` as a MEMORY.CSV line (CRLF, then a NUL): its length, or -1
/// (a value out of range, or `size` under SBX_CHIRP_MEM_LINE_MAX + 1).
///
/// # Safety
/// `c` null or valid; `out` `size` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_chirp_memory_line(
    c: *const SbxChirpChan,
    out: *mut c_char,
    size: u32,
) -> c_int {
    line_out(c, out, size, write_memory_line)
}

/// Channel `c` as a MEMEXT.CSV line (CRLF, then a NUL): as above.
///
/// # Safety
/// As for `sbx_chirp_memory_line`.
#[no_mangle]
pub unsafe extern "C" fn sbx_chirp_ext_line(
    c: *const SbxChirpChan,
    out: *mut c_char,
    size: u32,
) -> c_int {
    line_out(c, out, size, write_ext_line)
}

/// One MEMEXT.CSV line (`len` bytes, no line end needed) into *`out`: 1 a
/// channel's extras (mode FM and name empty: those are MEMORY.CSV's), 0 a
/// comment, blank or header line, -1 a bad line.
///
/// # Safety
/// `line` `len` readable bytes; `out` null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_chirp_ext_parse(
    line: *const c_char,
    len: u32,
    out: *mut SbxChirpChan,
) -> c_int {
    if line.is_null() {
        return -1;
    }
    // SAFETY: as the caller promises.
    let b = unsafe { core::slice::from_raw_parts(line.cast::<u8>(), len as usize) };
    match parse_ext_line(b) {
        Ok(Some(c)) => {
            // SAFETY: as the caller promises.
            if let Some(p) = unsafe { out.as_mut() } {
                *p = SbxChirpChan::from(&c);
            }
            1
        }
        Ok(None) => 0,
        Err(_) => -1,
    }
}

/// SBX_CHIRP_WHY_*'s short text ("tone mode"); "?" for none.
#[no_mangle]
pub extern "C" fn sbx_chirp_why_text(why: c_int) -> *const c_char {
    let t: &'static [u8] = match u8::try_from(why).ok().and_then(Why::from_code) {
        Some(w) => why_cstr(w),
        None => b"?\0",
    };
    t.as_ptr().cast()
}

fn why_cstr(w: Why) -> &'static [u8] {
    match w {
        Why::None => b"\0",
        Why::DuplexOff => b"duplex off\0",
        Why::ModeRxOnly => b"mode receive-only\0",
        Why::RxOutsideBand => b"RX outside amateur bands\0",
        Why::TxOutsideBand => b"TX outside amateur bands\0",
        Why::Location => b"location\0",
        Why::LocationRepeat => b"location again\0",
        Why::Frequency => b"frequency\0",
        Why::NotCovered => b"not receivable\0",
        Why::Mode => b"mode\0",
        Why::Duplex => b"duplex\0",
        Why::Offset => b"offset\0",
        Why::ToneMode => b"tone mode\0",
        Why::Tone => b"tone\0",
        Why::Dcs => b"DCS code\0",
        Why::Polarity => b"DCS polarity\0",
        Why::CrossMode => b"cross mode\0",
        Why::Skip => b"skip\0",
        Why::Full => b"no room\0",
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use chirp::Outcome;
    use core::mem::size_of;

    fn header_define(name: &str) -> i64 {
        let h = include_str!("../include/shackbox_chirp.h");
        let line = h
            .lines()
            .find(|l| l.starts_with("#define ") && l.split_whitespace().nth(1) == Some(name))
            .unwrap_or_else(|| panic!("{name} not in the header"));
        let v = line
            .split_whitespace()
            .nth(2)
            .expect("a value")
            .trim_matches(|c| c == '(' || c == ')');
        v.parse().expect("a number")
    }

    #[test]
    fn the_header_agrees() {
        assert_eq!(
            header_define("SBX_CHIRP_MEM_LINE_MAX"),
            chirp::MEM_LINE_MAX as i64
        );
        assert_eq!(
            header_define("SBX_CHIRP_EXT_LINE_MAX"),
            chirp::EXT_LINE_MAX as i64
        );
        assert_eq!(
            header_define("SBX_CHIRP_MEM_TEXT_MAX"),
            chirp::MEM_TEXT_MAX as i64
        );
        assert_eq!(
            header_define("SBX_CHIRP_EXT_TEXT_MAX"),
            chirp::EXT_TEXT_MAX as i64
        );
        assert_eq!(
            header_define("SBX_CHIRP_BAD_WORK"),
            SBX_CHIRP_BAD_WORK as i64
        );
        assert_eq!(header_define("SBX_CHIRP_E_EMPTY"), SBX_CHIRP_E_EMPTY as i64);
        assert_eq!(
            header_define("SBX_CHIRP_E_NOTCHIRP"),
            SBX_CHIRP_E_NOTCHIRP as i64
        );
        assert_eq!(
            header_define("SBX_CHIRP_E_MEM_SMALL"),
            SBX_CHIRP_E_MEM_SMALL as i64
        );
        assert_eq!(
            header_define("SBX_CHIRP_E_EXT_SMALL"),
            SBX_CHIRP_E_EXT_SMALL as i64
        );
        assert_eq!(header_define("SBX_CHIRP_E_ARGS"), SBX_CHIRP_E_ARGS as i64);
        assert_eq!(
            header_define("SBX_CHIRP_BAD_OPTS"),
            SBX_CHIRP_BAD_OPTS as i64
        );
        assert_eq!(
            header_define("SBX_CHIRP_CHAN_SIZE"),
            size_of::<SbxChirpChan>() as i64
        );
        assert_eq!(
            header_define("SBX_CHIRP_REPORT_SIZE"),
            size_of::<SbxChirpReport>() as i64
        );
        for w in 0..=23u8 {
            if let Some(why) = Why::from_code(w) {
                let name = format!("SBX_CHIRP_WHY_{}", why_macro(why));
                assert_eq!(header_define(&name), w as i64, "{name}");
                assert_eq!(
                    &why_cstr(why)[..why_cstr(why).len() - 1],
                    why.text().as_bytes()
                );
            }
        }
        for (d, n) in [
            (Duplex::Simplex, "SIMPLEX"),
            (Duplex::Plus, "PLUS"),
            (Duplex::Minus, "MINUS"),
            (Duplex::Split, "SPLIT"),
            (Duplex::Off, "OFF"),
        ] {
            assert_eq!(header_define(&format!("SBX_CHIRP_DUPLEX_{n}")), d as i64);
        }
        for (o, n) in [
            (Outcome::Imported, "IMPORTED"),
            (Outcome::RxOnly, "RX_ONLY"),
            (Outcome::Skipped, "SKIPPED"),
        ] {
            assert_eq!(header_define(&format!("SBX_CHIRP_{n}")), o as i64);
        }
        assert_eq!(
            header_define("SBX_CHIRP_DROP_NAME"),
            chirp::DROP_NAME as i64
        );
        assert_eq!(
            header_define("SBX_CHIRP_DROP_COMMENT"),
            chirp::DROP_COMMENT as i64
        );
        assert_eq!(
            header_define("SBX_CHIRP_DROP_DSTAR"),
            chirp::DROP_DSTAR as i64
        );
        assert_eq!(
            header_define("SBX_CHIRP_DROP_POWER"),
            chirp::DROP_POWER as i64
        );
    }

    fn why_macro(w: Why) -> &'static str {
        match w {
            Why::None => "NONE",
            Why::DuplexOff => "DUPLEX_OFF",
            Why::ModeRxOnly => "MODE_RX_ONLY",
            Why::RxOutsideBand => "RX_OUTSIDE_BAND",
            Why::TxOutsideBand => "TX_OUTSIDE_BAND",
            Why::Location => "LOCATION",
            Why::LocationRepeat => "LOCATION_REPEAT",
            Why::Frequency => "FREQUENCY",
            Why::NotCovered => "NOT_COVERED",
            Why::Mode => "MODE",
            Why::Duplex => "DUPLEX",
            Why::Offset => "OFFSET",
            Why::ToneMode => "TONE_MODE",
            Why::Tone => "TONE",
            Why::Dcs => "DCS",
            Why::Polarity => "POLARITY",
            Why::CrossMode => "CROSS_MODE",
            Why::Skip => "SKIP",
            Why::Full => "FULL",
        }
    }

    #[test]
    fn channels_survive_the_c_struct() {
        let csv = include_bytes!("../../chirp/tests/data/full.csv");
        let mut rd = Reader::new(Options {
            bands: Bands::new(Region::Us),
        });
        let mut rest = &csv[..];
        let mut n = 0;
        while !rest.is_empty() {
            let (u, r) = rd.feed(rest, &stock_coverage);
            rest = &rest[u..];
            if let Some(c) = r.and_then(|r| r.chan) {
                let back = chan_in(&SbxChirpChan::from(&c)).expect("in range");
                assert_eq!(back, c);
                n += 1;
            }
        }
        assert_eq!(n, 28);
    }
}
