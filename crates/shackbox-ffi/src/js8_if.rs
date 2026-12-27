//! C interface for JS8 (see `include/shackbox_js8.h` and `crates/js8`):
//! receive in memory the caller lends, the frames' text and the message
//! they join into; the frames and tones of a message to send (nothing here
//! keys a radio). Integers and pointers only; one task.
//!
//! The receiver and its buffers live in the caller's memory
//! (`sbx_js8_size` bytes for a submode and band: about 0.3 to 1.6 MB with
//! the audio kept), laid out as the state, then the transform's floats,
//! the audio and the spectrogram. The JSC dictionary is read from a file
//! through a callback the caller gives (`sbx_js8_set_dict`), a block at a
//! time; it is never in this library.

use core::cell::Cell;
use core::ffi::{c_char, c_int, c_void, CStr};
use core::mem::size_of;

use js8::assemble::{Assembler, Event, Piece, MESSAGE_MAX};
use js8::code::Frame;
use js8::inbox::{Action, Inbox};
use js8::jsc::{BlockRead, Dict};
use js8::message::{self, Message};
use js8::rx::{Bufs, Config, Decode, Layout, Rx};
use js8::text::Text;
use js8::Submode;

use crate::work;

/// Decodes kept from a slot, and finished messages.
pub const MAX_DECODES: usize = 24;
const MAX_DONE: usize = 4;
/// A frame's text, with its NUL.
pub const TEXT_LEN: usize = 100;

const TAG: u32 = 0x4a53_3831; // "JS81"

/// The work area is not one `sbx_js8_init` made.
pub const SBX_JS8_BAD_WORK: c_int = -9;
/// The submode or band is not usable.
pub const SBX_JS8_BAD_CONFIG: c_int = -3;

/// Reads `len` bytes at `offset` of the dictionary file into `buf`: 0, or
/// anything else on failure.
pub type ReadFn =
    unsafe extern "C" fn(ctx: *mut c_void, offset: u32, buf: *mut u8, len: u32) -> c_int;

#[derive(Clone, Copy)]
struct Reader {
    f: ReadFn,
    ctx: *mut c_void,
}

impl BlockRead for Reader {
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> bool {
        let Ok(n) = u32::try_from(buf.len()) else {
            return false;
        };
        // SAFETY: the caller's function, given a buffer of `n` bytes.
        unsafe { (self.f)(self.ctx, offset, buf.as_mut_ptr(), n) == 0 }
    }
}

/// A [`Reader`] that notes a read that failed: what was made of it then is
/// not used (a dictionary word missing in the middle of a text reads, to
/// the encoder, as text it cannot pack). The one reader here, so that the
/// message code is in the program once.
struct Watched<'a> {
    r: Reader,
    failed: &'a Cell<bool>,
}

impl BlockRead for Watched<'_> {
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> bool {
        let ok = self.r.read(offset, buf);
        if !ok {
            self.failed.set(true);
        }
        ok
    }
}

/// A frame read with the dictionary; when the dictionary could not be
/// read, as without one.
fn unpack_with(r: Reader, f: &Frame) -> Option<Message> {
    let failed = Cell::new(false);
    let m = Dict::open(Watched { r, failed: &failed })
        .and_then(|mut dict| message::unpack(f, Some(&mut dict)));
    if failed.get() {
        return message::unpack_nodict(f);
    }
    m
}

struct State {
    rx: Rx,
    utc_s: u32,
    n: usize,
    dec: [Decode; MAX_DECODES],
    text: [Text<TEXT_LEN>; MAX_DECODES],
    kind: [u8; MAX_DECODES],
    done_of: [i8; MAX_DECODES],
    done: [Text<MESSAGE_MAX>; MAX_DONE],
    asm: Assembler<8>,
    dict: Option<Reader>,
}

const NO_DECODE: Decode = Decode {
    frame: Frame {
        bits: [0; 9],
        kind: 0,
    },
    freq_hz: 0.0,
    dt_s: 0.0,
    snr_db: 0.0,
};

fn submode(n: c_int) -> Option<Submode> {
    Some(match n {
        0 => Submode::Normal,
        1 => Submode::Fast,
        2 => Submode::Turbo,
        3 => Submode::Slow,
        4 => Submode::Ultra,
        _ => return None,
    })
}

fn config(lo: c_int, hi: c_int, keep: c_int) -> Option<Config> {
    Some(Config {
        f_lo_hz: u32::try_from(lo).ok()?,
        f_hi_hz: u32::try_from(hi).ok()?,
        keep_audio: keep != 0,
    })
}

/// Bytes of the work area for a layout: the state (with room to align
/// it), 3 to align the buffers, the buffers.
fn need(lay: &Layout) -> usize {
    work::size::<State>() as usize + 3 + lay.bytes()
}

/// The state and its buffers in `mem`.
///
/// # Safety
/// `mem` is null or an area `sbx_js8_init` made (not done); one task.
unsafe fn g<'a>(mem: *mut c_void) -> Option<(&'a mut State, Bufs<'a>)> {
    // SAFETY: as the caller promises.
    let s = unsafe { work::get::<State>(mem, TAG) }?;
    let lay = *s.rx.layout();
    let base = (s as *mut State as usize + size_of::<State>() + 3) & !3;
    // SAFETY: init checked the area holds the state and, from `base`, the
    // three buffers in this order (floats first: `base` is 4-aligned, and
    // so is the end of the floats for the 16-bit audio).
    unsafe {
        let fft = core::slice::from_raw_parts_mut(base as *mut f32, lay.fft);
        let a = base + 4 * lay.fft;
        let audio = core::slice::from_raw_parts_mut(a as *mut i16, lay.audio);
        let wf = core::slice::from_raw_parts_mut((a + 2 * lay.audio) as *mut u8, lay.wf);
        Some((s, Bufs { audio, wf, fft }))
    }
}

/// Bytes `sbx_js8_init` needs for `submode` (0 Normal, 1 Fast, 2 Turbo,
/// 3 Slow, 4 Ultra) over `lo_hz..hi_hz`, keeping the slot's audio (more
/// decodes) or not; 0 if the submode or band is not usable.
#[no_mangle]
pub extern "C" fn sbx_js8_size(sub: c_int, lo_hz: c_int, hi_hz: c_int, keep_audio: c_int) -> u32 {
    let (Some(sub), Some(cfg)) = (submode(sub), config(lo_hz, hi_hz, keep_audio)) else {
        return 0;
    };
    Layout::new(sub, &cfg).map_or(0, |l| u32::try_from(need(&l)).unwrap_or(0))
}

/// Make a JS8 receiver in `mem` (`len` bytes, any alignment, the caller's
/// until `sbx_js8_done`). 0; -1 `mem` NULL; -2 `len` under `sbx_js8_size`;
/// -3 bad submode or band.
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_init(
    mem: *mut c_void,
    len: u32,
    sub: c_int,
    lo_hz: c_int,
    hi_hz: c_int,
    keep_audio: c_int,
) -> c_int {
    let (Some(sub), Some(cfg)) = (submode(sub), config(lo_hz, hi_hz, keep_audio)) else {
        return SBX_JS8_BAD_CONFIG;
    };
    let Some(rx) = Rx::new(sub, &cfg) else {
        return SBX_JS8_BAD_CONFIG;
    };
    if mem.is_null() {
        return work::WORK_NULL;
    }
    if (len as usize) < need(rx.layout()) {
        return work::WORK_SMALL;
    }
    // SAFETY: the caller's memory; each field written in place.
    unsafe {
        work::place::<State>(mem, len, TAG, |p| {
            core::ptr::addr_of_mut!((*p).rx).write(rx);
            core::ptr::addr_of_mut!((*p).utc_s).write(0);
            core::ptr::addr_of_mut!((*p).n).write(0);
            core::ptr::addr_of_mut!((*p).dec).write([NO_DECODE; MAX_DECODES]);
            core::ptr::addr_of_mut!((*p).text).write([Text::new(); MAX_DECODES]);
            core::ptr::addr_of_mut!((*p).kind).write([0; MAX_DECODES]);
            core::ptr::addr_of_mut!((*p).done_of).write([-1; MAX_DECODES]);
            core::ptr::addr_of_mut!((*p).done).write([Text::new(); MAX_DONE]);
            core::ptr::addr_of_mut!((*p).asm).write(Assembler::new(120));
            core::ptr::addr_of_mut!((*p).dict).write(None);
        })
    }
}

/// Mark `mem` unused; the caller may then free it.
///
/// # Safety
/// `mem` is null or an area `sbx_js8_init` made.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_done(mem: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<State>(mem, TAG) }
}

/// Read the JSC dictionary (`JS8JSC.BIN`, written by `tools/js8jsc`)
/// through `read(ctx, offset, buf, len)`, or no dictionary if `read` is
/// NULL (JSC text then reads as "[JSC text: dictionary not loaded]"). 0;
/// -1 the file is not a dictionary (none set); -9 bad work area.
///
/// # Safety
/// `mem` as above; `read` is NULL or a function safe to call with `ctx`
/// and a buffer, until the next `sbx_js8_set_dict` or `sbx_js8_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_set_dict(
    mem: *mut c_void,
    read: Option<ReadFn>,
    ctx: *mut c_void,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some((s, _)) = (unsafe { g(mem) }) else {
        return SBX_JS8_BAD_WORK;
    };
    s.dict = None;
    let Some(f) = read else {
        return 0;
    };
    let r = Reader { f, ctx };
    let failed = Cell::new(false);
    if Dict::open(Watched { r, failed: &failed }).is_none() {
        return -1;
    }
    s.dict = Some(r);
    0
}

/// Begin a slot at `utc_s` (seconds; the slot's start), then push its
/// audio. Forgets the last slot's decodes. 0, or -9.
///
/// # Safety
/// `mem` as above.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_start(mem: *mut c_void, utc_s: u32) -> c_int {
    // SAFETY: as the caller promises.
    let Some((s, mut b)) = (unsafe { g(mem) }) else {
        return SBX_JS8_BAD_WORK;
    };
    s.n = 0;
    s.utc_s = utc_s;
    if s.rx.start(&mut b) {
        0
    } else {
        SBX_JS8_BAD_WORK
    }
}

/// Feed 12 kHz signed 16-bit mono audio (any chunk size); past the slot's
/// end it is ignored.
///
/// # Safety
/// `mem` as above; `samples` is NULL or `n` readable values.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_push(mem: *mut c_void, samples: *const i16, n: u32) {
    if samples.is_null() {
        return;
    }
    // SAFETY: as the caller promises.
    let Some((s, mut b)) = (unsafe { g(mem) }) else {
        return;
    };
    // SAFETY: `n` readable values.
    let x = unsafe { core::slice::from_raw_parts(samples, n as usize) };
    s.rx.push(&mut b, x);
}

/// Milliseconds of audio taken this slot (0 for a bad area).
///
/// # Safety
/// `mem` as above.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_ms(mem: *mut c_void) -> u32 {
    // SAFETY: as the caller promises.
    unsafe { g(mem) }.map_or(0, |(s, _)| s.rx.ms())
}

fn piece_of(m: &Message) -> (u8, Piece) {
    match m {
        Message::Heartbeat { .. } => (0, Piece::Header),
        Message::Compound { .. } => (1, Piece::Header),
        Message::Directed { .. } => (2, Piece::Header),
        Message::Text { .. } => (3, Piece::Text),
        Message::NeedsDict => (4, Piece::Text),
    }
}

/// Decode the slot (call after its end, from a low-priority task), with
/// `passes` rounds (1 to 3; more than 1 only with the audio kept). The
/// number of frames, or -9.
///
/// # Safety
/// `mem` as above.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_finish(mem: *mut c_void, passes: c_int) -> c_int {
    // SAFETY: as the caller promises.
    let Some((s, mut b)) = (unsafe { g(mem) }) else {
        return SBX_JS8_BAD_WORK;
    };
    let passes = usize::try_from(passes).unwrap_or(1);
    s.n = s.rx.finish(&mut b, &mut s.dec, passes);
    let mut n_done = 0;
    let slot_s = s.rx.submode().slot_seconds();
    for i in 0..s.n {
        let d = s.dec[i];
        let m = match s.dict {
            Some(r) => unpack_with(r, &d.frame),
            None => message::unpack_nodict(&d.frame),
        };
        s.text[i].clear();
        s.done_of[i] = -1;
        let Some(m) = m else {
            s.kind[i] = 255;
            continue;
        };
        message::render(&m, &mut s.text[i]);
        let (kind, piece) = piece_of(&m);
        s.kind[i] = kind;
        let ev = s.asm.push(
            s.utc_s + slot_s,
            d.freq_hz,
            d.frame.kind,
            piece,
            s.text[i].as_bytes(),
        );
        if ev == Event::Complete && n_done < MAX_DONE {
            s.done[n_done] = *s.asm.done();
            s.done_of[i] = n_done as i8;
            n_done += 1;
        }
    }
    s.n as c_int
}

/// One decoded frame.
#[repr(C)]
pub struct Js8Decode {
    /// The twelve frame characters, NUL-terminated.
    pub frame: [u8; 13],
    /// Frame type bits: 1 first, 2 last, 4 fast data.
    pub kind: u8,
    /// 0 heartbeat/CQ, 1 compound call, 2 directed, 3 text, 4 JSC text
    /// without the dictionary, 255 unreadable.
    pub message: u8,
    /// 1 if this frame finished a message (`sbx_js8_message`).
    pub complete: u8,
    /// The frame as text, NUL-terminated.
    pub text: [u8; TEXT_LEN],
    /// Audio frequency of tone 0, tenths of a hertz.
    pub freq_dhz: i32,
    /// Signal to noise in 2500 Hz, dB.
    pub snr_db: i16,
    /// Start against the nominal start, hundredths of a second.
    pub dt_cs: i16,
}

/// Decode `i` of the last `sbx_js8_finish` into `out`: 0, or -1.
///
/// # Safety
/// `mem` as above; `out` is NULL or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_decode(mem: *mut c_void, i: c_int, out: *mut Js8Decode) -> c_int {
    // SAFETY: as the caller promises.
    let Some((s, _)) = (unsafe { g(mem) }) else {
        return -1;
    };
    let Ok(i) = usize::try_from(i) else {
        return -1;
    };
    if out.is_null() || i >= s.n {
        return -1;
    }
    let d = &s.dec[i];
    let mut frame = [0u8; 13];
    frame[..12].copy_from_slice(&d.frame.text());
    let mut text = [0u8; TEXT_LEN];
    let t = s.text[i].as_bytes();
    let n = t.len().min(TEXT_LEN - 1);
    text[..n].copy_from_slice(&t[..n]);
    let v = Js8Decode {
        frame,
        kind: d.frame.kind,
        message: s.kind[i],
        complete: (s.done_of[i] >= 0) as u8,
        text,
        freq_dhz: (d.freq_hz * 10.0) as i32,
        snr_db: d.snr_db.clamp(-99.0, 99.0) as i16,
        dt_cs: (d.dt_s * 100.0).clamp(-9999.0, 9999.0) as i16,
    };
    // SAFETY: `out` is writable.
    unsafe { out.write(v) };
    0
}

/// The message decode `i` finished, NUL-terminated in `buf` (`len`
/// bytes): its length, or -1 if decode `i` finished none.
///
/// # Safety
/// `mem` as above; `buf` is NULL or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_message(
    mem: *mut c_void,
    i: c_int,
    buf: *mut c_char,
    len: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some((s, _)) = (unsafe { g(mem) }) else {
        return -1;
    };
    let Ok(i) = usize::try_from(i) else {
        return -1;
    };
    if buf.is_null() || len == 0 || i >= s.n || s.done_of[i] < 0 {
        return -1;
    }
    let t = s.done[s.done_of[i] as usize].as_bytes();
    let n = t.len().min(len as usize - 1);
    // SAFETY: `len` writable bytes.
    unsafe {
        core::ptr::copy_nonoverlapping(t.as_ptr(), buf.cast::<u8>(), n);
        buf.add(n).write(0);
    }
    n as c_int
}

/// # Safety
/// `p` is NULL or a NUL-terminated string.
unsafe fn bytes<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        &[]
    } else {
        // SAFETY: as the caller promises.
        unsafe { CStr::from_ptr(p) }.to_bytes()
    }
}

/// Force identification (`MYCALL:` before plain text) and data only.
pub const SBX_JS8_FORCE_ID: c_int = 1;
pub const SBX_JS8_FORCE_DATA: c_int = 2;

/// The frames of a message to send (JS8Core's `build_message_frames`):
/// each as 12 characters and a NUL in `frames` (13 bytes a frame) and its
/// type in `types`, at most `max`. The dictionary through `read`/`ctx`
/// (NULL: none; then only Normal can send text, as Huffman). The count, or
/// -1 if the text cannot be sent or any read of the dictionary failed (no
/// frames are given then, so never a part of the text). Nothing is keyed.
///
/// # Safety
/// The strings are NULL or NUL-terminated; `frames` has `13 * max` and
/// `types` `max` writable bytes; `read` as for `sbx_js8_set_dict`.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_frames(
    mycall: *const c_char,
    grid: *const c_char,
    to: *const c_char,
    text: *const c_char,
    sub: c_int,
    flags: c_int,
    read: Option<ReadFn>,
    ctx: *mut c_void,
    frames: *mut c_char,
    types: *mut u8,
    max: c_int,
) -> c_int {
    let Some(sub) = submode(sub) else {
        return -1;
    };
    let Ok(max) = usize::try_from(max) else {
        return -1;
    };
    if frames.is_null() || types.is_null() || max == 0 {
        return -1;
    }
    let mut out = [Frame::default(); 32];
    let cap = max.min(out.len());
    // SAFETY: NUL-terminated or NULL.
    let (mycall, grid, to, text) = unsafe { (bytes(mycall), bytes(grid), bytes(to), bytes(text)) };
    let msg = message::Outgoing {
        mycall,
        mygrid: grid,
        selected: to,
        text,
        force_identify: flags & SBX_JS8_FORCE_ID != 0,
        force_data: flags & SBX_JS8_FORCE_DATA != 0,
        sub,
    };
    let failed = Cell::new(false);
    let n = match read {
        Some(f) => {
            let r = Reader { f, ctx };
            let Some(mut d) = Dict::open(Watched { r, failed: &failed }) else {
                return -1;
            };
            message::build_frames(&msg, Some(&mut d), &mut out[..cap])
        }
        None => message::build_frames::<Watched>(&msg, None, &mut out[..cap]),
    };
    if failed.get() {
        return -1;
    }
    let Some(n) = n else {
        return -1;
    };
    for (k, f) in out[..n].iter().enumerate() {
        let t = f.text();
        // SAFETY: room for `max` frames and types.
        unsafe {
            core::ptr::copy_nonoverlapping(t.as_ptr(), frames.add(13 * k).cast::<u8>(), 12);
            frames.add(13 * k + 12).write(0);
            types.add(k).write(f.kind);
        }
    }
    n as c_int
}

/// The 79 tones (0..7) of a frame (12 characters, its type) in a submode:
/// 0, or -1.
///
/// # Safety
/// `frame` is NULL or 12 readable bytes; `out` NULL or 79 writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_tones(
    sub: c_int,
    frame: *const c_char,
    kind: c_int,
    out: *mut u8,
) -> c_int {
    let Some(sub) = submode(sub) else {
        return -1;
    };
    if frame.is_null() || out.is_null() {
        return -1;
    }
    // SAFETY: 12 readable bytes.
    let s = unsafe { core::slice::from_raw_parts(frame.cast::<u8>(), 12) };
    let Some(f) = Frame::from_text(s, (kind & 7) as u8) else {
        return -1;
    };
    let t = js8::code::tones(sub, &f);
    // SAFETY: 79 writable bytes.
    unsafe { core::ptr::copy_nonoverlapping(t.as_ptr(), out, t.len()) };
    0
}

/// A submode's slot length (s), start into the slot (ms) and samples a
/// symbol; -1 for a bad submode.
#[no_mangle]
pub extern "C" fn sbx_js8_slot_seconds(sub: c_int) -> c_int {
    submode(sub).map_or(-1, |s| s.slot_seconds() as c_int)
}

#[no_mangle]
pub extern "C" fn sbx_js8_start_ms(sub: c_int) -> c_int {
    submode(sub).map_or(-1, |s| s.start_ms() as c_int)
}

#[no_mangle]
pub extern "C" fn sbx_js8_symbol_samples(sub: c_int) -> c_int {
    submode(sub).map_or(-1, |s| s.symbol_samples() as c_int)
}

// ---------------------------------------------------------------------------
// The store-and-forward inbox and relay (crates/js8 inbox.rs). Its notes
// live in memory the caller lends (sbx_js8_inbox_bytes), like the receiver;
// it serialises to one card file the firmware reads and writes. Nothing
// here keys a radio: a relay or a delivery is handed back as text.
// ---------------------------------------------------------------------------

/// How many notes the inbox holds.
pub const INBOX_N: usize = 32;
type Box32 = Inbox<INBOX_N>;
const INBOX_TAG: u32 = 0x4a38_4942; // "J8IB"

/// A call field with its NUL.
pub const INBOX_CALL: usize = 17;
/// A note's body with its NUL.
pub const INBOX_BODY: usize = 97;

pub const INBOX_IGNORE: c_int = 0;
pub const INBOX_STORED: c_int = 1;
pub const INBOX_QUERY: c_int = 2;
pub const INBOX_RELAY: c_int = 3;

/// One stored note, for `sbx_js8_inbox_get`.
#[repr(C)]
pub struct Js8Note {
    pub to: [c_char; INBOX_CALL],
    pub from: [c_char; INBOX_CALL],
    pub body: [c_char; INBOX_BODY],
    pub utc_s: u32,
    pub flags: u8,
}

/// What a completed message meant, for `sbx_js8_inbox_handle`.
#[repr(C)]
pub struct Js8Action {
    /// `INBOX_IGNORE`, `INBOX_STORED`, `INBOX_QUERY` or `INBOX_RELAY`.
    pub kind: c_int,
    /// The stored note's index (STORED only).
    pub index: c_int,
    /// The station that asked (QUERY only), NUL-ended.
    pub call: [c_char; INBOX_CALL],
    /// The text to relay (RELAY only), NUL-ended.
    pub text: [c_char; INBOX_BODY],
}

/// Write `src` into a C string buffer of `dst.len()` bytes, NUL-ended.
fn put_cstr(dst: &mut [c_char], src: &[u8]) {
    let k = src.len().min(dst.len().saturating_sub(1));
    for (d, &s) in dst.iter_mut().zip(&src[..k]) {
        *d = s as c_char;
    }
    if let Some(end) = dst.get_mut(k) {
        *end = 0;
    }
}

/// The bytes of a NUL-ended C string, or empty if `p` is null.
///
/// # Safety
/// `p` is null or a NUL-ended string.
unsafe fn cstr<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        &[]
    } else {
        // SAFETY: as the caller promises.
        unsafe { CStr::from_ptr(p) }.to_bytes()
    }
}

/// Bytes the caller must lend for the inbox (`sbx_js8_inbox_init`).
#[no_mangle]
pub extern "C" fn sbx_js8_inbox_bytes() -> u32 {
    work::size::<Box32>()
}

/// Make an empty inbox in `mem` (`len` bytes, any alignment, the caller's
/// until `sbx_js8_inbox_done`). 0; -1 NULL; -2 too small.
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_inbox_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; Inbox::new() is all-zero and small.
    unsafe { work::place::<Box32>(mem, len, INBOX_TAG, |p| p.write(Inbox::new())) }
}

/// Mark `mem` unused; the caller may then free it.
///
/// # Safety
/// `mem` is null or an area `sbx_js8_inbox_init` made.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_inbox_done(mem: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<Box32>(mem, INBOX_TAG) }
}

/// # Safety
/// `mem` is an inbox area; `my_call` and `text` are NUL-ended or NULL;
/// `out` is NULL or a writable `Js8Action`.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_inbox_handle(
    mem: *mut c_void,
    my_call: *const c_char,
    text: *const c_char,
    now_s: u32,
    out: *mut Js8Action,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(ib) = (unsafe { work::get::<Box32>(mem, INBOX_TAG) }) else {
        return SBX_JS8_BAD_WORK;
    };
    // SAFETY: as the caller promises.
    let (call, msg) = unsafe { (cstr(my_call), cstr(text)) };
    let act = ib.handle(call, msg, now_s);
    let mut v = Js8Action {
        kind: INBOX_IGNORE,
        index: -1,
        call: [0; INBOX_CALL],
        text: [0; INBOX_BODY],
    };
    match &act {
        Action::Ignore => {}
        Action::Stored(i) => {
            v.kind = INBOX_STORED;
            v.index = *i as c_int;
        }
        Action::Query(c) => {
            v.kind = INBOX_QUERY;
            put_cstr(&mut v.call, c.as_bytes());
        }
        Action::Relay(t) => {
            v.kind = INBOX_RELAY;
            put_cstr(&mut v.text, t.as_bytes());
        }
    }
    let kind = v.kind;
    if !out.is_null() {
        // SAFETY: the caller's writable Js8Action.
        unsafe { out.write(v) };
    }
    kind
}

/// How many notes are held, or -9 on a bad area.
///
/// # Safety
/// `mem` is null or an inbox area.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_inbox_count(mem: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    (unsafe { work::get::<Box32>(mem, INBOX_TAG) }).map_or(SBX_JS8_BAD_WORK, |ib| ib.len() as c_int)
}

/// Read note `i` into `out`. 0, or -1 (no such note) / -9 (bad area).
///
/// # Safety
/// `mem` is an inbox area; `out` is a writable `Js8Note`.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_inbox_get(mem: *mut c_void, i: c_int, out: *mut Js8Note) -> c_int {
    // SAFETY: as the caller promises.
    let Some(ib) = (unsafe { work::get::<Box32>(mem, INBOX_TAG) }) else {
        return SBX_JS8_BAD_WORK;
    };
    let Some(e) = usize::try_from(i).ok().and_then(|i| ib.get(i)) else {
        return -1;
    };
    let mut v = Js8Note {
        to: [0; INBOX_CALL],
        from: [0; INBOX_CALL],
        body: [0; INBOX_BODY],
        utc_s: e.utc_s,
        flags: e.flags,
    };
    put_cstr(&mut v.to, e.to.as_bytes());
    put_cstr(&mut v.from, e.from.as_bytes());
    put_cstr(&mut v.body, e.body.as_bytes());
    if !out.is_null() {
        // SAFETY: the caller's writable Js8Note.
        unsafe { out.write(v) };
    }
    0
}

/// Write the text to deliver note `i` (`<to> MSG <body>`) into `buf`
/// (`len` bytes, NUL-ended). Its length, or -1 (no such note / no room) /
/// -9 (bad area). Does not key anything.
///
/// # Safety
/// `mem` is an inbox area; `buf` is `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_inbox_deliver(
    mem: *mut c_void,
    i: c_int,
    buf: *mut c_char,
    len: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(ib) = (unsafe { work::get::<Box32>(mem, INBOX_TAG) }) else {
        return SBX_JS8_BAD_WORK;
    };
    let Ok(i) = usize::try_from(i) else {
        return -1;
    };
    let mut t: Text<160> = Text::new();
    if !ib.deliver_text(i, &mut t) {
        return -1;
    }
    let bytes = t.as_bytes();
    if buf.is_null() || (len as usize) < bytes.len() + 1 {
        return -1;
    }
    // SAFETY: buf has len >= bytes.len()+1 writable bytes.
    let dst = unsafe { core::slice::from_raw_parts_mut(buf as *mut u8, len as usize) };
    dst[..bytes.len()].copy_from_slice(bytes);
    dst[bytes.len()] = 0;
    bytes.len() as c_int
}

/// Mark note `i` delivered.
///
/// # Safety
/// `mem` is null or an inbox area.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_inbox_mark(mem: *mut c_void, i: c_int) {
    // SAFETY: as the caller promises.
    if let (Some(ib), Ok(i)) = (
        unsafe { work::get::<Box32>(mem, INBOX_TAG) },
        usize::try_from(i),
    ) {
        ib.mark_delivered(i);
    }
}

/// Drop note `i`.
///
/// # Safety
/// `mem` is null or an inbox area.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_inbox_remove(mem: *mut c_void, i: c_int) {
    // SAFETY: as the caller promises.
    if let (Some(ib), Ok(i)) = (
        unsafe { work::get::<Box32>(mem, INBOX_TAG) },
        usize::try_from(i),
    ) {
        ib.remove(i);
    }
}

/// Drop every note.
///
/// # Safety
/// `mem` is null or an inbox area.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_inbox_clear(mem: *mut c_void) {
    // SAFETY: as the caller promises.
    if let Some(ib) = unsafe { work::get::<Box32>(mem, INBOX_TAG) } {
        ib.clear();
    }
}

/// Bytes `sbx_js8_inbox_save` needs now.
///
/// # Safety
/// `mem` is null or an inbox area.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_inbox_save_len(mem: *mut c_void) -> u32 {
    // SAFETY: as the caller promises.
    (unsafe { work::get::<Box32>(mem, INBOX_TAG) }).map_or(0, |ib| ib.save_len() as u32)
}

/// Write the notes to `buf` (`len` bytes). The length written, or 0 (too
/// small / bad area).
///
/// # Safety
/// `mem` is an inbox area; `buf` is `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_inbox_save(mem: *mut c_void, buf: *mut u8, len: u32) -> u32 {
    // SAFETY: as the caller promises.
    let Some(ib) = (unsafe { work::get::<Box32>(mem, INBOX_TAG) }) else {
        return 0;
    };
    if buf.is_null() {
        return 0;
    }
    // SAFETY: buf has len writable bytes.
    let dst = unsafe { core::slice::from_raw_parts_mut(buf, len as usize) };
    ib.save(dst) as u32
}

/// Read notes from `buf` (`len` bytes). 1 if it was a sound file; 0 on
/// anything else (the inbox is then empty) or a bad area.
///
/// # Safety
/// `mem` is an inbox area; `buf` is `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_js8_inbox_load(mem: *mut c_void, buf: *const u8, len: u32) -> c_int {
    // SAFETY: as the caller promises.
    let Some(ib) = (unsafe { work::get::<Box32>(mem, INBOX_TAG) }) else {
        return 0;
    };
    if buf.is_null() {
        ib.clear();
        return 0;
    }
    // SAFETY: buf has len readable bytes.
    let src = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    ib.load(src) as c_int
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Memory at every byte offset holds the receiver and its buffers, and
    /// nothing is written past the size asked for.
    #[test]
    fn any_alignment_and_no_writes_past_the_end() {
        let size = sbx_js8_size(1, 500, 1500, 0) as usize;
        assert!(size > 0);
        let silence = [0i16; 1200];
        for off in 0..4 {
            let mut mem = vec![0xA5u8; size + off + 64];
            let m = mem[off..].as_mut_ptr().cast::<c_void>();
            assert_eq!(unsafe { sbx_js8_init(m, size as u32, 1, 500, 1500, 0) }, 0);
            assert_eq!(unsafe { sbx_js8_start(m, 0) }, 0);
            for _ in 0..100 {
                unsafe { sbx_js8_push(m, silence.as_ptr(), silence.len() as u32) };
            }
            assert_eq!(unsafe { sbx_js8_finish(m, 1) }, 0);
            unsafe { sbx_js8_done(m) };
            assert!(mem[off + size..].iter().all(|&b| b == 0xA5));
        }
    }

    /// Frames from a dictionary given through the callback.
    #[test]
    fn frames_through_a_read_callback() {
        unsafe extern "C" fn read(ctx: *mut c_void, offset: u32, buf: *mut u8, len: u32) -> c_int {
            // SAFETY: ctx is the test's &[u8]; buf has len bytes.
            let file = unsafe { &*(ctx as *const &[u8]) };
            let (o, n) = (offset as usize, len as usize);
            match file.get(o..o + n) {
                Some(s) => {
                    unsafe { core::ptr::copy_nonoverlapping(s.as_ptr(), buf, n) };
                    0
                }
                None => -1,
            }
        }
        let bogus: &[u8] = b"not a dictionary file at all, not one bit of it";
        let ctx = &bogus as *const &[u8] as *mut c_void;
        let (mut frames, mut types) = ([0 as c_char; 13 * 4], [0u8; 4]);
        let call = c"W1BAW".as_ptr();
        let grid = c"HM50".as_ptr();
        let text = c"HELLO".as_ptr();
        let n = unsafe {
            sbx_js8_frames(
                call,
                grid,
                core::ptr::null(),
                text,
                1,
                0,
                Some(read),
                ctx,
                frames.as_mut_ptr(),
                types.as_mut_ptr(),
                4,
            )
        };
        assert_eq!(n, -1);
        let size = sbx_js8_size(0, 100, 3100, 0) as usize;
        let mut mem = vec![0u8; size];
        let m = mem.as_mut_ptr().cast::<c_void>();
        assert_eq!(unsafe { sbx_js8_init(m, size as u32, 0, 100, 3100, 0) }, 0);
        assert_eq!(unsafe { sbx_js8_set_dict(m, Some(read), ctx) }, -1);
        assert_eq!(unsafe { sbx_js8_set_dict(m, None, ctx) }, 0);
        // Normal sends text as Huffman without a dictionary.
        let n = unsafe {
            sbx_js8_frames(
                call,
                grid,
                core::ptr::null(),
                text,
                0,
                0,
                None,
                ctx,
                frames.as_mut_ptr(),
                types.as_mut_ptr(),
                4,
            )
        };
        assert!(n >= 1);
        assert_eq!(frames[12], 0);
        assert_eq!(types[0] & 1, 1);
    }

    /// A small dictionary file (`js8::jsc`'s layout) of `words`.
    fn small_dict(words: &[&str]) -> Vec<u8> {
        let mut f = js8::jsc::MAGIC.to_vec();
        let text: Vec<u8> = words.iter().flat_map(|w| w.bytes()).collect();
        let max = words.iter().map(|w| w.len()).max().unwrap_or(0);
        for v in [words.len(), text.len(), max, 0, 0, 0] {
            f.extend_from_slice(&(v as u32).to_le_bytes());
        }
        let mut at = 0u32;
        f.extend_from_slice(&at.to_le_bytes());
        for w in words {
            at += w.len() as u32;
            f.extend_from_slice(&at.to_le_bytes());
        }
        let mut order: Vec<u32> = (0..words.len() as u32).collect();
        order.sort_by_key(|&i| words[i as usize]);
        for i in order {
            f.extend_from_slice(&i.to_le_bytes());
        }
        f.extend_from_slice(&text);
        f
    }

    /// The file, how many reads it answers, how many were asked.
    struct Failing {
        file: Vec<u8>,
        good: u32,
        asked: u32,
    }

    unsafe extern "C" fn read_failing(
        ctx: *mut c_void,
        offset: u32,
        buf: *mut u8,
        len: u32,
    ) -> c_int {
        // SAFETY: ctx is the test's Failing; buf has len bytes.
        let c = unsafe { &mut *ctx.cast::<Failing>() };
        c.asked += 1;
        if c.asked > c.good {
            return -1;
        }
        match c.file.get(offset as usize..(offset + len) as usize) {
            Some(s) => {
                // SAFETY: as above.
                unsafe { core::ptr::copy_nonoverlapping(s.as_ptr(), buf, s.len()) };
                0
            }
            None => -1,
        }
    }

    fn frames_of(c: &mut Failing, sub: c_int) -> (c_int, Vec<c_char>) {
        let (mut frames, mut types) = (vec![0 as c_char; 13 * 8], [0u8; 8]);
        c.asked = 0;
        // SAFETY: strings with a NUL, room for 8 frames, the reader's context.
        let n = unsafe {
            sbx_js8_frames(
                c"W1BAW".as_ptr(),
                c"JJ00".as_ptr(),
                core::ptr::null(),
                c"HELLO WORLD HELLO WORLD".as_ptr(),
                sub,
                0,
                Some(read_failing),
                (c as *mut Failing).cast(),
                frames.as_mut_ptr(),
                types.as_mut_ptr(),
                8,
            )
        };
        (n, frames)
    }

    /// A dictionary read that fails, whichever one it is, refuses the whole
    /// message: no frames of a part of it, none of it packed another way.
    #[test]
    fn a_failed_dictionary_read_sends_nothing() {
        for sub in [0, 1] {
            let mut c = Failing {
                file: small_dict(&["E", "H", "HELLO", "L", "O", "WORLD", "W", "R", "D"]),
                good: u32::MAX,
                asked: 0,
            };
            let (n, _) = frames_of(&mut c, sub);
            assert!(n >= 1);
            let reads = c.asked;
            assert!(reads > 20);
            for good in 0..reads {
                c.good = good;
                let (n, frames) = frames_of(&mut c, sub);
                assert_eq!(n, -1, "submode {sub}, read {good} of {reads} failed");
                assert!(frames.iter().all(|&b| b == 0));
            }
        }
    }

    /// A frame of JSC text whose dictionary read fails reads as it does
    /// without a dictionary, not as an unreadable frame.
    #[test]
    fn a_failed_read_reads_as_without_the_dictionary() {
        let mut c = Failing {
            file: small_dict(&["HELLO", "WORLD"]),
            good: u32::MAX,
            asked: 0,
        };
        let (n, frames) = frames_of(&mut c, 1);
        assert!(n >= 1);
        let text: Vec<u8> = frames[..12].iter().map(|&b| b as u8).collect();
        let f = Frame::from_text(&text, 4).expect("a frame");
        let r = Reader {
            f: read_failing,
            ctx: (&mut c as *mut Failing).cast(),
        };
        c.asked = 0;
        assert!(matches!(unpack_with(r, &f), Some(Message::Text { .. })));
        let reads = c.asked;
        for good in 0..reads {
            c.asked = 0;
            c.good = good;
            assert_eq!(unpack_with(r, &f), Some(Message::NeedsDict));
        }
    }
}
