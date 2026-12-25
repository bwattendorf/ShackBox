//! C interface for a 1200-baud packet **monitor** (see
//! `include/shackbox_pktmon.h`).
//!
//! Discriminator samples (24 kHz) go in; one `aprs::afsk::Demod` turns them
//! into NRZI-decoded data bits, and each bit is given to both
//! `fx25::rx::Combined` (plain AX.25 and FX.25 on the same bits) and an
//! `il2p::rx::Receiver`. Every frame that comes out — AX.25, FX.25-repaired
//! or IL2P — is formatted as a TNC2 monitor line (`SRC>DST,path:info`) with
//! a frame-type code, and queued for the caller to read.
//!
//! This is the receive side only: it reuses the same decoders the FX.25,
//! IL2P and APRS interfaces expose, so nothing is duplicated, and nothing
//! here keys a transmitter. Integers and pointers only; one task.
//!
//! IL2P's optional trailing CRC is expected off: a monitor cannot know what
//! a sender uses, and with it off a frame still decodes whether or not the
//! sender appends the CRC (the trailing bytes, if any, are taken as the
//! start of the next packet and found to be noise), at a slightly higher
//! chance of a false frame in noise (see `shackbox_il2p.h`).

use core::cell::UnsafeCell;
use core::ffi::c_int;

use aprs::afsk::Demod;
use aprs::ax25::{Frame, SliceWriter};
use fx25::rx::{Combined, CombinedEvent};
use il2p::rx::{Event as Il2pEvent, Levels, Receiver as Il2pRx};

/// Frames kept waiting for the caller to read.
const QUEUE: usize = 12;
/// Bytes of TNC2 text kept for each queued frame (a longer line is cut).
const TEXT_MAX: usize = 256;
/// Raw frame bytes decoded for display (addresses, control and the start of
/// the info; a longer IL2P payload's tail is not shown).
const FRAME_BYTES: usize = 340;

/// How a frame was carried.
pub const PKTMON_AX25: u8 = 1;
pub const PKTMON_FX25: u8 = 2;
pub const PKTMON_IL2P: u8 = 3;

// Frame-type codes (from the AX.25 control byte; modulo 8). The firmware
// turns these into the labels it shows.
const FT_I: u8 = 0; // information (connected data)
const FT_RR: u8 = 1;
const FT_RNR: u8 = 2;
const FT_REJ: u8 = 3;
const FT_SREJ: u8 = 4;
const FT_SABM: u8 = 5;
const FT_SABME: u8 = 6;
const FT_DISC: u8 = 7;
const FT_DM: u8 = 8;
const FT_UA: u8 = 9;
const FT_FRMR: u8 = 10;
const FT_UI: u8 = 11;
const FT_XID: u8 = 12;
const FT_TEST: u8 = 13;
const FT_U: u8 = 14; // another unnumbered frame

/// One decoded frame for the caller (C: `struct sbx_pktmon_frame`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxPktmonFrame {
    /// `PKTMON_AX25`, `PKTMON_FX25` or `PKTMON_IL2P`.
    pub kind: u8,
    /// The frame type (`FT_*` above): I, RR, SABM, UI and so on.
    pub ftype: u8,
    /// Bytes the Reed-Solomon decoders repaired (FX.25, IL2P); 0 otherwise.
    pub corrected: u16,
    /// Length of the TNC2 text put in the caller's buffer.
    pub len: u16,
}

/// Monitor counts since `sbx_pktmon_init` (C: `struct sbx_pktmon_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxPktmonCounts {
    /// Plain AX.25 frames.
    pub ax25: u32,
    /// FX.25-repaired frames.
    pub fx25: u32,
    /// IL2P frames.
    pub il2p: u32,
    /// Bytes repaired across FX.25 and IL2P frames.
    pub corrected: u32,
    /// Frames dropped because the queue was full when they arrived.
    pub dropped: u32,
}

#[derive(Clone, Copy)]
struct Rec {
    info: SbxPktmonFrame,
    text: [u8; TEXT_MAX],
}

struct State {
    demod: Demod,
    fx: Combined,
    il2p: Il2pRx,
    levels: Levels,
    started: bool,
    q: [Rec; QUEUE],
    head: usize, // oldest
    n: usize,    // queued
    counts: SbxPktmonCounts,
}

struct Global(UnsafeCell<State>);
// One task only (module comment).
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(State {
    demod: Demod::new(),
    fx: Combined::new(),
    il2p: Il2pRx::new(),
    levels: Levels::new(),
    started: false,
    q: [Rec {
        info: SbxPktmonFrame {
            kind: 0,
            ftype: 0,
            corrected: 0,
            len: 0,
        },
        text: [0; TEXT_MAX],
    }; QUEUE],
    head: 0,
    n: 0,
    counts: SbxPktmonCounts {
        ax25: 0,
        fx25: 0,
        il2p: 0,
        corrected: 0,
        dropped: 0,
    },
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry (module comment). Every exported
    // function takes this reference once and threads it down; none calls
    // another exported function or re-enters `st()` while it holds one.
    unsafe { &mut *ST.0.get() }
}

/// The frame type from the control byte (`is_ui` from the frame). AX.25
/// modulo 8; a monitor label only.
fn frame_type(control: u8, is_ui: bool) -> u8 {
    if is_ui {
        return FT_UI;
    }
    if control & 1 == 0 {
        return FT_I;
    }
    if control & 3 == 1 {
        // Supervisory: the kind is in bits 2..3.
        return match (control >> 2) & 3 {
            0 => FT_RR,
            1 => FT_RNR,
            2 => FT_REJ,
            _ => FT_SREJ,
        };
    }
    // Unnumbered: match the modifier bits (P/F cleared).
    match control & 0xEF {
        0x2F => FT_SABM,
        0x6F => FT_SABME,
        0x43 => FT_DISC,
        0x0F => FT_DM,
        0x63 => FT_UA,
        0x87 => FT_FRMR,
        0xAF => FT_XID,
        0xE3 => FT_TEST,
        _ => FT_U,
    }
}

/// Format a frame (AX.25 bytes, no FCS) as a TNC2 line and queue it.
fn queue_frame(s: &mut State, frame: &[u8], kind: u8, corrected: u16) {
    let Some(f) = Frame::decode(frame) else {
        return; // not a frame we can read: ignore (never a crash)
    };
    match kind {
        PKTMON_FX25 => s.counts.fx25 += 1,
        PKTMON_IL2P => s.counts.il2p += 1,
        _ => s.counts.ax25 += 1,
    }
    s.counts.corrected = s.counts.corrected.wrapping_add(corrected as u32);
    if s.n == QUEUE {
        // Drop the oldest so the newest is always kept.
        s.head = (s.head + 1) % QUEUE;
        s.n -= 1;
        s.counts.dropped += 1;
    }
    let slot = (s.head + s.n) % QUEUE;
    let rec = &mut s.q[slot];
    let mut w = SliceWriter::new(&mut rec.text[..TEXT_MAX - 1]);
    let _ = f.write_tnc2(&mut w); // stops cleanly if it would overrun
    let len = w.len;
    rec.text[len] = 0;
    rec.info = SbxPktmonFrame {
        kind,
        ftype: frame_type(f.control, f.is_ui()),
        corrected,
        len: len as u16,
    };
    s.n += 1;
}

/// Feed one NRZI-decoded data bit to every decoder and queue what comes out.
fn feed_bit(s: &mut State, b: u8) {
    // Plain AX.25 and FX.25 on the same bits.
    if let Some(ev) = s.fx.push(b) {
        let mut tmp = [0u8; FRAME_BYTES];
        let (kind, corrected, len) = match ev {
            CombinedEvent::Plain { len } => (PKTMON_AX25, 0u16, len),
            CombinedEvent::Fx25 { len, corrected, .. } => (PKTMON_FX25, corrected as u16, len),
            CombinedEvent::Fx25Failed { .. } => (0, 0, 0),
        };
        if kind != 0 {
            let fr = s.fx.frame();
            let n = len.min(tmp.len()).min(fr.len());
            tmp[..n].copy_from_slice(&fr[..n]);
            queue_frame(s, &tmp[..n], kind, corrected);
        }
    }
    // IL2P on the line bits recovered from the same NRZI bits.
    let line = s.levels.push(b);
    if let Some(Il2pEvent::Frame { len, corrected, .. }) = s.il2p.push(line) {
        let mut tmp = [0u8; FRAME_BYTES];
        let fr = s.il2p.frame();
        let n = len.min(tmp.len()).min(fr.len());
        tmp[..n].copy_from_slice(&fr[..n]);
        queue_frame(s, &tmp[..n], PKTMON_IL2P, corrected);
    }
}

/// Start or restart the monitor: the decoders reset, the queue emptied, the
/// counts zeroed.
#[no_mangle]
pub extern "C" fn sbx_pktmon_init() {
    let s = st();
    s.demod = Demod::new();
    s.demod.init();
    s.fx = Combined::new();
    s.il2p = Il2pRx::new();
    s.il2p.set_trailing_crc(false);
    s.levels = Levels::new();
    s.started = true;
    s.head = 0;
    s.n = 0;
    s.counts = SbxPktmonCounts::default();
}

/// Empty the queue and zero the counts without touching the decoders'
/// bit-level state (a frame half received is not lost).
#[no_mangle]
pub extern "C" fn sbx_pktmon_clear() {
    let s = st();
    s.head = 0;
    s.n = 0;
    s.counts = SbxPktmonCounts::default();
}

/// Push `n` discriminator samples (24 kHz, any scale, either polarity).
/// Does nothing before `sbx_pktmon_init` or with bad arguments.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_pktmon_push(x: *const i16, n: c_int) {
    let s = st();
    if x.is_null() || n <= 0 || !s.started {
        return;
    }
    // SAFETY: the caller's samples, `n` of them.
    let xs = unsafe { core::slice::from_raw_parts(x, n as usize) };
    for &sample in xs {
        if let Some(b) = s.demod.push(sample) {
            feed_bit(s, b);
        }
    }
}

/// Copy the oldest queued frame's TNC2 text into `out` (NUL-terminated, cut
/// to `cap`) and its details into `*info` (if not NULL), and remove it from
/// the queue. Returns the text length (without the NUL), or 0 if the queue
/// is empty.
///
/// # Safety
/// `out` points to `cap` bytes; `info` is NULL or points to a
/// `struct sbx_pktmon_frame`.
#[no_mangle]
pub unsafe extern "C" fn sbx_pktmon_read(
    out: *mut core::ffi::c_char,
    cap: c_int,
    info: *mut SbxPktmonFrame,
) -> c_int {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    let s = st();
    if s.n == 0 {
        if !info.is_null() {
            // SAFETY: the caller's struct.
            unsafe { *info = SbxPktmonFrame::default() };
        }
        return 0;
    }
    let rec = &s.q[s.head];
    let want = (rec.info.len as usize).min(cap as usize - 1);
    // SAFETY: `out` has `cap` bytes; we write `want` bytes and a NUL.
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    o[..want].copy_from_slice(&rec.text[..want]);
    o[want] = 0;
    let mut got = rec.info;
    got.len = want as u16;
    if !info.is_null() {
        // SAFETY: the caller's struct.
        unsafe { *info = got };
    }
    s.head = (s.head + 1) % QUEUE;
    s.n -= 1;
    want as c_int
}

/// Frames waiting to be read.
#[no_mangle]
pub extern "C" fn sbx_pktmon_available() -> c_int {
    st().n as c_int
}

/// The monitor counts since `sbx_pktmon_init`.
///
/// # Safety
/// `c` is NULL or points to a `struct sbx_pktmon_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_pktmon_counts(c: *mut SbxPktmonCounts) {
    if c.is_null() {
        return;
    }
    // SAFETY: the caller's struct.
    unsafe { *c = st().counts };
}

#[cfg(test)]
mod tests {
    use super::*;
    use aprs::afsk::Modulator;
    use aprs::ax25::{Addr, CmdResp, Fields};

    /// Modulate `frame` (no FCS) as Bell 202 AFSK; the modulator's frequency
    /// output stands in for the FM discriminator, as the FX.25 and IL2P
    /// interface tests do.
    fn afsk_samples(frame: &[u8]) -> Vec<i16> {
        let mut m = Modulator::new();
        m.init();
        assert!(m.send(frame)); // the modulator adds the FCS itself
        let mut out = Vec::new();
        while m.busy() {
            out.push(m.next_sample());
        }
        out
    }

    fn push(frame: &[u8]) {
        let s = afsk_samples(frame);
        unsafe { sbx_pktmon_push(s.as_ptr(), s.len() as c_int) };
    }

    fn ui_frame(src: &str, info: &[u8]) -> Vec<u8> {
        let dst = Addr::parse("APRS").unwrap();
        let src = Addr::parse(src).unwrap();
        let mut b = [0u8; 340];
        let n = aprs::ax25::encode_ui(&dst, &src, &[], info, &mut b).unwrap();
        b[..n].to_vec()
    }

    fn u_frame(control: u8) -> Vec<u8> {
        let dst = Addr::parse("N0XYZ").unwrap();
        let src = Addr::parse("W1ABC").unwrap();
        let mut b = [0u8; 64];
        let f = Fields {
            dst: &dst,
            src: &src,
            digis: &[],
            cr: CmdResp::Command,
            control,
            pid: None,
            info: &[],
        };
        let n = aprs::ax25::encode_frame(&f, &mut b).unwrap();
        b[..n].to_vec()
    }

    fn read_one() -> Option<(String, SbxPktmonFrame)> {
        let mut buf = [0i8; 300];
        let mut info = SbxPktmonFrame::default();
        let n = unsafe { sbx_pktmon_read(buf.as_mut_ptr(), 300, &mut info) };
        if n == 0 {
            return None;
        }
        let bytes: Vec<u8> = buf[..n as usize].iter().map(|&c| c as u8).collect();
        Some((String::from_utf8(bytes).unwrap(), info))
    }

    fn drain() -> Vec<(String, SbxPktmonFrame)> {
        let mut got = Vec::new();
        while let Some(r) = read_one() {
            got.push(r);
        }
        got
    }

    // The monitor is one static: every case runs inside this one test.
    #[test]
    fn monitor() {
        // Frame-type decoding (a unit of pure logic).
        assert_eq!(frame_type(0x2F, false), FT_SABM);
        assert_eq!(frame_type(0x63, false), FT_UA);
        assert_eq!(frame_type(0x43, false), FT_DISC);
        assert_eq!(frame_type(0x0F, false), FT_DM);
        assert_eq!(frame_type(0x03, true), FT_UI);
        assert_eq!(frame_type(0x00, false), FT_I);
        assert_eq!(frame_type(0x01, false), FT_RR);
        assert_eq!(frame_type(0x05, false), FT_RNR);
        assert_eq!(frame_type(0x09, false), FT_REJ);

        sbx_pktmon_init();
        assert_eq!(sbx_pktmon_available(), 0);
        assert!(read_one().is_none());

        // A plain AX.25 UI frame, then a connected-mode SABM and a UA.
        push(&ui_frame("W1ABC-9", b"hello packet"));
        push(&u_frame(0x2F)); // SABM
        push(&u_frame(0x63)); // UA

        let got = drain();
        assert!(
            got.iter().any(|(t, i)| t == "W1ABC-9>APRS:hello packet"
                && i.kind == PKTMON_AX25
                && i.ftype == FT_UI),
            "AX.25 UI frame not monitored: {got:?}"
        );
        assert!(
            got.iter()
                .any(|(t, i)| t == "W1ABC>N0XYZ:" && i.ftype == FT_SABM),
            "SABM not monitored: {got:?}"
        );
        assert!(
            got.iter().any(|(_, i)| i.ftype == FT_UA),
            "UA not monitored: {got:?}"
        );

        let mut c = SbxPktmonCounts::default();
        unsafe { sbx_pktmon_counts(&mut c) };
        assert!(c.ax25 >= 3, "counts: {c:?}");

        // The queue drops the oldest, keeps the newest, never crashes.
        sbx_pktmon_init();
        for i in 0..(QUEUE as u32 + 5) {
            push(&ui_frame("W1ABC", format!("n{i}").as_bytes()));
        }
        unsafe { sbx_pktmon_counts(&mut c) };
        assert!(c.dropped > 0, "nothing dropped though the queue is small");
        assert!((sbx_pktmon_available() as usize) <= QUEUE);
        let last = drain().pop().unwrap();
        assert!(last.0.contains('n'));

        // Push before init / bad arguments: safe, nothing queued.
        let s = st();
        s.started = false;
        s.head = 0;
        s.n = 0;
        let one = [0i16; 10];
        unsafe { sbx_pktmon_push(one.as_ptr(), 10) };
        unsafe { sbx_pktmon_push(core::ptr::null(), 10) };
        unsafe { sbx_pktmon_push(one.as_ptr(), 0) };
        assert_eq!(sbx_pktmon_available(), 0);
    }
}
