//! C interface for NAVTEX receive (see `include/shackbox_navtex.h`).
//!
//! Audio from the SSB path (8000, 12000 or 16000 Hz) is pushed in; the
//! decoded characters wait in a small ring for a live text window, and each
//! finished message waits (one at a time) to be taken with its header.
//! Receive only: nothing here transmits. Integers and pointers only; one
//! task.

use core::ffi::{c_char, c_int, c_void};
use core::sync::atomic::{AtomicPtr, Ordering};
use navtex::message::{mandatory, subject_name, Filter, Header};
use navtex::rx::{Receiver, Rx, TEXT_MAX};

use crate::work;

const RING: usize = 512;

/// A finished message's header and how it came (C: `struct sbx_navtex_msg`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxNavtexMsg {
    /// B1, the station's letter.
    pub station: u8,
    /// B2, the kind of message.
    pub subject: u8,
    /// B3B4, 0..=99.
    pub serial: u8,
    /// 1: ended with NNNN; 0: cut short.
    pub complete: u8,
    /// 1: the same B1-B4 was received well before (serial 00 never is).
    pub repeat: u8,
    /// 1: longer than the 4096 bytes kept; the rest was dropped.
    pub truncated: u8,
    /// Text bytes (without the NUL).
    pub len: u16,
    /// Characters both copies lost (shown as `*`).
    pub errors: u16,
    pub reserved: u16,
    /// Counts the messages finished since `rx_init`.
    pub seq: u32,
}

/// Counts for a quality display (C: `struct sbx_navtex_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxNavtexCounts {
    /// Characters with both copies good.
    pub both: u32,
    /// Characters repaired from the other copy.
    pub one: u32,
    /// Characters lost (both copies mutilated).
    pub none: u32,
    pub syncs: u32,
    pub bad_headers: u32,
    /// Finished messages overwritten before they were taken.
    pub msgs_lost: u32,
    /// Characters dropped because the text ring was full.
    pub chars_lost: u32,
}

/// Where the receiver's output goes.
struct Sink {
    ring: [u8; RING],
    head: usize,
    len: usize,
    chars_lost: u32,
    done: [u8; TEXT_MAX],
    msg: SbxNavtexMsg,
    waiting: bool,
    seq: u32,
    msgs_lost: u32,
}

impl Sink {
    /// What the receiver gives, into the ring and the message slot.
    fn take(&mut self, e: Rx) {
        match e {
            Rx::Char(c) => {
                if self.len < RING {
                    self.ring[(self.head + self.len) % RING] = c;
                    self.len += 1;
                } else {
                    self.chars_lost += 1;
                }
            }
            Rx::Begin(_) => {}
            Rx::Message(m) => {
                if self.waiting {
                    self.msgs_lost += 1;
                }
                let n = m.text.len().min(TEXT_MAX);
                self.done[..n].copy_from_slice(&m.text[..n]);
                self.seq = self.seq.wrapping_add(1);
                self.msg = SbxNavtexMsg {
                    station: m.header.station,
                    subject: m.header.subject,
                    serial: m.header.serial,
                    complete: m.complete as u8,
                    repeat: m.repeat as u8,
                    truncated: m.truncated as u8,
                    len: n as u16,
                    errors: m.errors.min(u16::MAX as usize) as u16,
                    reserved: 0,
                    seq: self.seq,
                };
                self.waiting = true;
            }
        }
    }
}

struct State {
    rx: Option<Receiver>,
    out: Sink,
}

// The state (about 12 kB, mostly the receiver) lives in memory the caller
// lends (`work`), not a static held whether the NAVTEX page is open or not:
// `sbx_navtex_work_init` makes it while the page is open, `sbx_navtex_work_done`
// takes it back. With no area lent every call does nothing (0, or nothing).
const TAG: u32 = 0x4e56_5458; // "NVTX"

/// The lent work area holding the state (`sbx_navtex_work_init`), or null.
static WORK: AtomicPtr<c_void> = AtomicPtr::new(core::ptr::null_mut());

/// An empty sink (no characters, no message waiting), as the static once
/// started.
const fn empty_sink() -> Sink {
    Sink {
        ring: [0; RING],
        head: 0,
        len: 0,
        chars_lost: 0,
        done: [0; TEXT_MAX],
        msg: SbxNavtexMsg {
            station: 0,
            subject: 0,
            serial: 0,
            complete: 0,
            repeat: 0,
            truncated: 0,
            len: 0,
            errors: 0,
            reserved: 0,
            seq: 0,
        },
        waiting: false,
        seq: 0,
        msgs_lost: 0,
    }
}

/// Bytes of RAM the state takes: the work area's size (lent while in use,
/// not static).
pub const RAM_BYTES: usize = work::size::<State>() as usize;

/// The state, if a work area is lent. Not inlined: the many callers each
/// asking for it inline would cost code on the ARM.
#[inline(never)]
fn st() -> Option<&'static mut State> {
    // SAFETY: WORK is null or the area given to sbx_navtex_work_init, the
    // caller's until sbx_navtex_work_done (which clears WORK first); one
    // task, no re-entry, and no call keeps the reference past its return.
    unsafe { work::get::<State>(WORK.load(Ordering::Acquire), TAG) }
}

/// Bytes `sbx_navtex_work_init` needs for the state (any alignment).
#[no_mangle]
pub extern "C" fn sbx_navtex_work_size() -> u32 {
    work::size::<State>()
}

/// Lend `mem` (`len` bytes, the caller's until `sbx_navtex_work_done`) for
/// the NAVTEX state: no receiver (call `sbx_navtex_rx_init` to start one),
/// an empty sink. Returns 0; -1 `mem` NULL, -2 `len` under
/// `sbx_navtex_work_size()`, -3 an area is lent already (done it first);
/// on refusal nothing is written and nothing changes.
///
/// # Safety
/// `mem` is NULL or `len` writable bytes nothing else uses until
/// `sbx_navtex_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_navtex_work_init(mem: *mut c_void, len: u32) -> c_int {
    if st().is_some() {
        return -3;
    }
    // SAFETY: the caller's memory, as promised. `rx` is None (no receiver
    // built on the stack); the sink is small.
    let r = unsafe {
        work::place::<State>(mem, len, TAG, |p| {
            use core::ptr::addr_of_mut;
            addr_of_mut!((*p).rx).write(None);
            addr_of_mut!((*p).out).write(empty_sink());
        })
    };
    if r == 0 {
        WORK.store(mem, Ordering::Release);
    }
    r
}

/// Take the NAVTEX work area back: every call after this does nothing (as
/// with none lent) until the next `sbx_navtex_work_init`; the caller may then
/// free it. Nothing lent: nothing.
#[no_mangle]
pub extern "C" fn sbx_navtex_work_done() {
    let mem = WORK.swap(core::ptr::null_mut(), Ordering::AcqRel);
    // SAFETY: mem is null or the area given to sbx_navtex_work_init, still
    // the caller's (they free it only after this call).
    unsafe { work::done::<State>(mem, TAG) };
}

/// Start (or restart) the receiver: `rate_hz` 8000, 12000 or 16000,
/// `center_hz` the audio frequency half-way between the two tones (1000
/// with the radio in USB 1 kHz below the carrier). Everything is
/// forgotten, the repeat list too. Returns 0, or -1 for values it does not
/// take.
#[no_mangle]
pub extern "C" fn sbx_navtex_rx_init(rate_hz: c_int, center_hz: c_int) -> c_int {
    if rate_hz <= 0 || center_hz <= 0 {
        return -1;
    }
    let Some(r) = Receiver::new(rate_hz as u32, center_hz as u32) else {
        return -1;
    };
    let Some(s) = st() else { return -1 };
    s.rx = Some(r);
    let o = &mut s.out;
    o.head = 0;
    o.len = 0;
    o.chars_lost = 0;
    o.waiting = false;
    o.seq = 0;
    o.msgs_lost = 0;
    0
}

/// A new centre, keeping the repeat list (a message being read is ended
/// and waits to be taken). 0, or -1 (nothing changed).
#[no_mangle]
pub extern "C" fn sbx_navtex_rx_retune(center_hz: c_int) -> c_int {
    let Some(State { rx, out }) = st() else {
        return -1;
    };
    let Some(r) = rx.as_mut() else { return -1 };
    if center_hz <= 0 {
        return -1;
    }
    let ok = r.retune(center_hz as u32, &mut |e| out.take(e));
    if ok {
        0
    } else {
        -1
    }
}

/// Audio in.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_navtex_rx_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let Some(State { rx, out }) = st() else {
        return;
    };
    let Some(r) = rx.as_mut() else { return };
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    r.push(x, &mut |e| out.take(e));
}

/// Copy up to `cap` decoded characters out (LF for a new line, `*` for a
/// lost character); returns how many.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_navtex_rx_read(out: *mut c_char, cap: c_int) -> c_int {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    let Some(st) = st() else { return 0 };
    let s = &mut st.out;
    let n = s.len.min(cap as usize);
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, n) };
    for v in o.iter_mut() {
        *v = s.ring[s.head];
        s.head = (s.head + 1) % RING;
    }
    s.len -= n;
    n as c_int
}

/// Bit 0: in step with a signal (phased); bit 1: reading a message;
/// bit 2: the tones were found the wrong way round. 0 before `rx_init`.
#[no_mangle]
pub extern "C" fn sbx_navtex_rx_state() -> c_int {
    st().and_then(|s| s.rx.as_ref()).map_or(0, |r| {
        r.phased() as c_int | (r.in_message() as c_int) << 1 | (r.reversed() as c_int) << 2
    })
}

/// The AFC's correction, Hz (positive: the signal is higher than the
/// centre).
#[no_mangle]
pub extern "C" fn sbx_navtex_rx_afc() -> c_int {
    st().and_then(|s| s.rx.as_ref()).map_or(0, |r| {
        let v = r.afc_hz();
        (if v < 0.0 { v - 0.5 } else { v + 0.5 }) as c_int
    })
}

/// The counts since `rx_init`.
///
/// # Safety
/// `out` points to a `struct sbx_navtex_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_navtex_rx_counts(out: *mut SbxNavtexCounts) {
    if out.is_null() {
        return;
    }
    let Some(s) = st() else { return };
    let mut c = SbxNavtexCounts {
        msgs_lost: s.out.msgs_lost,
        chars_lost: s.out.chars_lost,
        ..Default::default()
    };
    if let Some(r) = s.rx.as_ref() {
        let f = r.stats();
        c.both = f.both;
        c.one = f.one;
        c.none = f.none;
        c.syncs = f.syncs;
        c.bad_headers = r.bad_headers();
    }
    unsafe { *out = c };
}

/// The finished message, if one waits: its header into `m`, its text
/// (NUL-terminated, cut to `cap - 1`) into `text`. Returns 1, or 0 when
/// none waits. Each message is given once.
///
/// # Safety
/// `m` points to a `struct sbx_navtex_msg`, `text` to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_navtex_msg_take(
    m: *mut SbxNavtexMsg,
    text: *mut c_char,
    cap: c_int,
) -> c_int {
    if m.is_null() || text.is_null() || cap <= 0 {
        return 0;
    }
    let Some(st) = st() else { return 0 };
    let s = &mut st.out;
    if !s.waiting {
        return 0;
    }
    s.waiting = false;
    let n = (s.msg.len as usize).min(cap as usize - 1);
    let o = unsafe { core::slice::from_raw_parts_mut(text as *mut u8, n + 1) };
    o[..n].copy_from_slice(&s.done[..n]);
    o[n] = 0;
    unsafe { *m = s.msg };
    1
}

/// Whether the page shows a message: `stations` and `subjects` have bit 0
/// for A ... bit 25 for Z. Serial 00 and kinds A, B, D and L are always
/// shown (M.540-2 Annex II § 2.1.2, § 6; IMO NAVTEX Manual). 1 or 0.
#[no_mangle]
pub extern "C" fn sbx_navtex_shows(
    station: c_int,
    subject: c_int,
    serial: c_int,
    stations: u32,
    subjects: u32,
) -> c_int {
    let h = Header {
        station: station as u8,
        subject: subject as u8,
        serial: serial.clamp(0, 99) as u8,
    };
    Filter { stations, subjects }.shows(&h) as c_int
}

/// 1 for a kind that must not be filtered out (A, B, D, L).
#[no_mangle]
pub extern "C" fn sbx_navtex_mandatory(subject: c_int) -> c_int {
    ((0..=255).contains(&subject) && mandatory(subject as u8)) as c_int
}

/// What kind B2 is, in words (IMO NAVTEX Manual), NUL-terminated into
/// `out` (cut to `cap - 1`); returns the length, 0 for a non-letter.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_navtex_subject_name(
    subject: c_int,
    out: *mut c_char,
    cap: c_int,
) -> c_int {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    let name = if (0..=255).contains(&subject) {
        subject_name(subject as u8).as_bytes()
    } else {
        b""
    };
    let n = name.len().min(cap as usize - 1);
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, n + 1) };
    o[..n].copy_from_slice(&name[..n]);
    o[n] = 0;
    n as c_int
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::f64::consts::PI;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    /// A work area big enough for the state, lent for the test (the `Vec`
    /// must outlive every call, so the caller keeps it).
    fn lend() -> Vec<u8> {
        let mut mem = vec![0u8; sbx_navtex_work_size() as usize];
        assert_eq!(
            unsafe { sbx_navtex_work_init(mem.as_mut_ptr().cast(), mem.len() as u32) },
            0
        );
        mem
    }

    #[test]
    fn with_no_work_area_every_call_does_nothing() {
        let _g = LOCK.lock().unwrap();
        sbx_navtex_work_done(); // clear any area a previous test left
        assert_eq!(sbx_navtex_rx_init(8000, 1000), -1);
        assert_eq!(sbx_navtex_rx_retune(1500), -1);
        assert_eq!(sbx_navtex_rx_state(), 0);
        assert_eq!(sbx_navtex_rx_afc(), 0);
        let mut b = [0 as c_char; 8];
        assert_eq!(unsafe { sbx_navtex_rx_read(b.as_mut_ptr(), 8) }, 0);
        let mut m = SbxNavtexMsg::default();
        assert_eq!(unsafe { sbx_navtex_msg_take(&mut m, b.as_mut_ptr(), 8) }, 0);
        let buf = [0i16; 8];
        unsafe { sbx_navtex_rx_push(buf.as_ptr(), 8) };
        let mut c = SbxNavtexCounts::default();
        unsafe { sbx_navtex_rx_counts(&mut c) };
        assert_eq!((c.both, c.syncs, c.msgs_lost), (0, 0, 0));
        // A pure function still works with no area.
        assert_eq!(sbx_navtex_mandatory(b'D' as c_int), 1);
    }

    #[test]
    fn work_init_refuses_a_second_area_and_small_or_null_memory() {
        let _g = LOCK.lock().unwrap();
        sbx_navtex_work_done();
        assert_eq!(
            unsafe { sbx_navtex_work_init(core::ptr::null_mut(), 1 << 20) },
            -1
        );
        let need = sbx_navtex_work_size();
        let mut small = vec![0u8; (need - 1) as usize];
        assert_eq!(
            unsafe { sbx_navtex_work_init(small.as_mut_ptr().cast(), small.len() as u32) },
            -2
        );
        let mut mem = vec![0u8; need as usize];
        assert_eq!(
            unsafe { sbx_navtex_work_init(mem.as_mut_ptr().cast(), mem.len() as u32) },
            0
        );
        let mut mem2 = vec![0u8; need as usize];
        assert_eq!(
            unsafe { sbx_navtex_work_init(mem2.as_mut_ptr().cast(), mem2.len() as u32) },
            -3
        );
        sbx_navtex_work_done();
    }

    /// A whole NAVTEX emission as audio, from the M.476-5 / M.540-2 rules
    /// (the crate's own test encoder lives in its tests; this is a small
    /// copy of the framing for the C side).
    fn emission(id: &str, body: &str, center: f64, rate: u32) -> Vec<i16> {
        use navtex::ccir476::{find, ALPHA, FIGS, LTRS, REP, TABLE};
        let sh = |w| {
            TABLE
                .iter()
                .find(|t| t.letter == w)
                .map(|t| t.code)
                .unwrap()
        };
        let mut chars: Vec<(u8, u8)> = vec![(REP, ALPHA); 16];
        chars.push((sh(LTRS), sh(LTRS)));
        let mut figs = false;
        for &c in format!("ZCZC {id}\r\n{body}\r\nNNNN\r\n\n").as_bytes() {
            let (code, case) = find(c).unwrap();
            if let Some(f) = case {
                if f != figs {
                    let s = sh(if f { FIGS } else { LTRS });
                    chars.push((s, s));
                    figs = f;
                }
            }
            chars.push((code, code));
        }
        let n = chars.len() as i64;
        let mut bits = Vec::new();
        for s in 0..=(2 * n + 4) {
            let c = if s % 2 == 0 {
                chars.get((s / 2) as usize).map_or(ALPHA, |p| p.0)
            } else if s < 5 {
                ALPHA
            } else {
                chars[((s - 5) / 2) as usize].1
            };
            bits.extend((0..7).rev().map(|k| c >> k & 1 == 1));
        }
        let per = rate as usize / 100;
        let mut ph = 0.0f64;
        let mut a = vec![0i16; rate as usize / 2];
        for b in bits {
            let f = center + if b { 85.0 } else { -85.0 };
            for _ in 0..per {
                ph += 2.0 * PI * f / rate as f64;
                a.push((6000.0 * ph.sin()) as i16);
            }
        }
        a.extend(vec![0i16; rate as usize / 2]);
        a
    }

    fn take_one() -> Option<(SbxNavtexMsg, String)> {
        let mut m = SbxNavtexMsg::default();
        let mut t = [0 as c_char; 200];
        if unsafe { sbx_navtex_msg_take(&mut m, t.as_mut_ptr(), 200) } == 0 {
            return None;
        }
        let s = unsafe { core::ffi::CStr::from_ptr(t.as_ptr()) }
            .to_str()
            .unwrap()
            .to_owned();
        Some((m, s))
    }

    #[test]
    fn a_message_through_the_c_interface() {
        let _g = LOCK.lock().unwrap();
        sbx_navtex_work_done();
        let mut _mem = lend();
        assert_eq!(sbx_navtex_rx_init(11_025, 1000), -1);
        assert_eq!(sbx_navtex_rx_init(8000, 100), -1);
        assert_eq!(sbx_navtex_rx_init(8000, 1000), 0);
        let a = emission("OE12", "FOG ADVISORY\r\nAREA 4.", 1000.0, 8000);
        let mut live = Vec::new();
        let mut phased = false;
        for c in a.chunks(160) {
            unsafe { sbx_navtex_rx_push(c.as_ptr(), c.len() as c_int) };
            phased |= sbx_navtex_rx_state() & 1 != 0;
            let mut b = [0 as c_char; 64];
            let n = unsafe { sbx_navtex_rx_read(b.as_mut_ptr(), 64) };
            live.extend(b[..n as usize].iter().map(|&c| c as u8));
        }
        assert!(phased);
        assert_eq!(sbx_navtex_rx_state() & 1, 0, "end of emission: stand-by");
        assert!(String::from_utf8(live)
            .unwrap()
            .contains("ZCZC OE12\nFOG ADVISORY\nAREA 4.\nNNNN"));
        let (m, text) = take_one().unwrap();
        assert_eq!(
            (m.station, m.subject, m.serial, m.complete, m.repeat, m.errors),
            (b'O', b'E', 12, 1, 0, 0)
        );
        assert_eq!(text, "FOG ADVISORY\nAREA 4.");
        assert_eq!(m.len as usize, text.len());
        assert_eq!(m.seq, 1);
        assert!(take_one().is_none(), "given once");
        // The same again: a repeat; then a retune keeps the repeat list.
        assert_eq!(sbx_navtex_rx_retune(1500), 0);
        assert_eq!(sbx_navtex_rx_retune(50), -1);
        let a = emission("OE12", "FOG ADVISORY\r\nAREA 4.", 1500.0, 8000);
        unsafe { sbx_navtex_rx_push(a.as_ptr(), a.len() as c_int) };
        let (m, _) = take_one().unwrap();
        assert_eq!((m.repeat, m.seq), (1, 2));
        let mut c = SbxNavtexCounts::default();
        unsafe { sbx_navtex_rx_counts(&mut c) };
        assert_eq!((c.none, c.syncs, c.msgs_lost), (0, 2, 0));
        assert!(c.both > 40);
        assert_eq!(sbx_navtex_rx_afc(), 0);
        sbx_navtex_work_done(); // release before `_mem` drops
    }

    #[test]
    fn a_long_text_is_cut_to_the_callers_buffer_and_null_is_safe() {
        let _g = LOCK.lock().unwrap();
        sbx_navtex_work_done();
        let mut _mem = lend();
        assert_eq!(sbx_navtex_rx_init(12_000, 1700), 0);
        let a = emission("SA00", "0123456789 0123456789", 1700.0, 12_000);
        unsafe { sbx_navtex_rx_push(a.as_ptr(), a.len() as c_int) };
        let mut m = SbxNavtexMsg::default();
        let mut t = [1 as c_char; 8];
        assert_eq!(unsafe { sbx_navtex_msg_take(&mut m, t.as_mut_ptr(), 8) }, 1);
        assert_eq!(
            unsafe { core::ffi::CStr::from_ptr(t.as_ptr()) }.to_bytes(),
            b"0123456"
        );
        assert_eq!(m.len, 21);
        unsafe {
            sbx_navtex_rx_push(core::ptr::null(), 5);
            assert_eq!(sbx_navtex_rx_read(core::ptr::null_mut(), 5), 0);
            assert_eq!(
                sbx_navtex_msg_take(core::ptr::null_mut(), t.as_mut_ptr(), 8),
                0
            );
            sbx_navtex_rx_counts(core::ptr::null_mut());
            assert_eq!(
                sbx_navtex_subject_name(b'A' as c_int, core::ptr::null_mut(), 8),
                0
            );
        }
        sbx_navtex_work_done(); // release before `_mem` drops
    }

    #[test]
    fn filter_and_names() {
        let o = 1u32 << (b'O' - b'A');
        let e = 1u32 << (b'E' - b'A');
        assert_eq!(sbx_navtex_shows(b'O' as c_int, b'E' as c_int, 5, o, e), 1);
        assert_eq!(sbx_navtex_shows(b'P' as c_int, b'E' as c_int, 5, o, e), 0);
        assert_eq!(sbx_navtex_shows(b'P' as c_int, b'B' as c_int, 5, o, e), 1);
        assert_eq!(sbx_navtex_shows(b'P' as c_int, b'C' as c_int, 0, o, e), 1);
        assert_eq!(sbx_navtex_mandatory(b'D' as c_int), 1);
        assert_eq!(sbx_navtex_mandatory(b'E' as c_int), 0);
        assert_eq!(sbx_navtex_mandatory(-1), 0);
        let mut b = [0 as c_char; 12];
        let n = unsafe { sbx_navtex_subject_name(b'B' as c_int, b.as_mut_ptr(), 12) };
        assert_eq!(n, 11);
        assert_eq!(
            unsafe { core::ffi::CStr::from_ptr(b.as_ptr()) }.to_bytes(),
            b"Meteorologi"
        );
        assert_eq!(unsafe { sbx_navtex_subject_name(7, b.as_mut_ptr(), 12) }, 0);
    }
}
