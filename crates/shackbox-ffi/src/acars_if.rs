//! C interface for ACARS receive (see `include/shackbox_acars.h`).
//!
//! AM receive audio at 12 kHz is pushed in; each decoded message waits in
//! a small queue (4) with its fields and text until taken. A message that
//! failed the block check is given with `bcs_ok = 0`, never as good.
//! Receive only: nothing here transmits. Integers and pointers only; one
//! task.

use acars::message::{Message, MSG_TEXT_MAX};
use acars::rx::Receiver;
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};

const QUEUE: usize = 4;

/// A message's fields (C: `struct sbx_acars_msg`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxAcarsMsg {
    /// The address field as sent, NUL-terminated.
    pub addr: [u8; 8],
    /// The registration (address without leading padding).
    pub reg: [u8; 8],
    /// Downlinks: the 6-character flight id; empty otherwise.
    pub flight: [u8; 8],
    /// Downlinks: the 4-character message number; empty otherwise.
    pub msg_no: [u8; 8],
    pub mode: u8,
    pub ack: u8,
    pub label: [u8; 2],
    pub block_id: u8,
    /// 1: every block passed the BCS; 0: failed.
    pub bcs_ok: u8,
    /// 1: ended with ETX.
    pub complete: u8,
    pub blocks: u8,
    pub has_pos: u8,
    pub reserved: u8,
    pub text_len: u16,
    pub parity_errors: u16,
    /// Where the raw position text starts.
    pub pos_at: u16,
    /// Thousandths of a degree (unconfirmed scaling), north positive.
    pub lat_mdeg: i32,
    /// Thousandths of a degree (unconfirmed scaling), east positive.
    pub lon_mdeg: i32,
    pub seq: u32,
}

/// Counts for a quality display (C: `struct sbx_acars_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxAcarsCounts {
    pub syncs: u32,
    pub bad_headers: u32,
    pub too_long: u32,
    pub good: u32,
    pub failed: u32,
    pub repeats: u32,
    pub msgs_lost: u32,
}

const EMPTY: SbxAcarsMsg = SbxAcarsMsg {
    addr: [0; 8],
    reg: [0; 8],
    flight: [0; 8],
    msg_no: [0; 8],
    mode: 0,
    ack: 0,
    label: [0; 2],
    block_id: 0,
    bcs_ok: 0,
    complete: 0,
    blocks: 0,
    has_pos: 0,
    reserved: 0,
    text_len: 0,
    parity_errors: 0,
    pos_at: 0,
    lat_mdeg: 0,
    lon_mdeg: 0,
    seq: 0,
};

/// Copy `s` into a NUL-terminated field (cut to 7).
fn field(s: &[u8]) -> [u8; 8] {
    let mut f = [0u8; 8];
    for (d, &c) in f.iter_mut().zip(s.iter().take(7)) {
        *d = c;
    }
    f
}

/// The finished messages waiting to be taken.
struct Queue {
    msgs: [SbxAcarsMsg; QUEUE],
    texts: [[u8; MSG_TEXT_MAX]; QUEUE],
    head: usize,
    len: usize,
    seq: u32,
    lost: u32,
}

impl Queue {
    fn put(&mut self, m: &Message) {
        if self.len == QUEUE {
            // Full: the oldest goes.
            self.head = (self.head + 1) % QUEUE;
            self.len -= 1;
            self.lost = self.lost.wrapping_add(1);
        }
        let i = (self.head + self.len) % QUEUE;
        let n = m.text.len().min(MSG_TEXT_MAX);
        if let (Some(t), Some(slot)) = (self.texts.get_mut(i), self.msgs.get_mut(i)) {
            t[..n].copy_from_slice(&m.text[..n]);
            self.seq = self.seq.wrapping_add(1);
            let pos = m.position();
            *slot = SbxAcarsMsg {
                addr: field(&m.address),
                reg: field(m.registration()),
                flight: field(m.flight().unwrap_or(b"")),
                msg_no: field(m.msg_no().unwrap_or(b"")),
                mode: m.mode,
                ack: m.ack,
                label: m.label,
                block_id: m.block_id,
                bcs_ok: m.bcs_ok as u8,
                complete: m.complete as u8,
                blocks: m.blocks,
                has_pos: pos.is_some() as u8,
                reserved: 0,
                text_len: n as u16,
                parity_errors: m.parity_errors,
                pos_at: pos.map_or(0, |p| p.at as u16),
                lat_mdeg: pos.map_or(0, |p| p.lat_mdeg),
                lon_mdeg: pos.map_or(0, |p| p.lon_mdeg),
                seq: self.seq,
            };
            self.len += 1;
        }
    }
}

struct State {
    rx: Option<Receiver>,
    q: Queue,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(State {
    rx: None,
    q: Queue {
        msgs: [EMPTY; QUEUE],
        texts: [[0; MSG_TEXT_MAX]; QUEUE],
        head: 0,
        len: 0,
        seq: 0,
        lost: 0,
    },
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// Start (or restart) the receiver for `rate_hz` audio (12000 only).
/// Everything is forgotten. Returns 0, or -1 for another rate.
#[no_mangle]
pub extern "C" fn sbx_acars_init(rate_hz: c_int) -> c_int {
    if rate_hz <= 0 {
        return -1;
    }
    let Some(r) = Receiver::with_rate(rate_hz as u32) else {
        return -1;
    };
    let s = st();
    s.rx = Some(r);
    s.q.head = 0;
    s.q.len = 0;
    s.q.seq = 0;
    s.q.lost = 0;
    0
}

/// AM audio in.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_acars_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let State { rx, q } = st();
    let Some(r) = rx.as_mut() else { return };
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    r.push(x, &mut |m| q.put(m));
}

/// Bit 0: inside a block; bit 1: a multi-block message waits for its
/// next block. 0 before `init`.
#[no_mangle]
pub extern "C" fn sbx_acars_state() -> c_int {
    st().rx
        .as_ref()
        .map_or(0, |r| r.in_block() as c_int | (r.building() as c_int) << 1)
}

/// Give a multi-block message still being built now (as incomplete).
#[no_mangle]
pub extern "C" fn sbx_acars_flush() {
    let State { rx, q } = st();
    if let Some(r) = rx.as_mut() {
        r.flush(&mut |m| q.put(m));
    }
}

/// The counts since `init`.
///
/// # Safety
/// `out` points to a `struct sbx_acars_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_acars_counts(out: *mut SbxAcarsCounts) {
    if out.is_null() {
        return;
    }
    let s = st();
    let mut c = SbxAcarsCounts {
        msgs_lost: s.q.lost,
        ..Default::default()
    };
    if let Some(r) = s.rx.as_ref() {
        let t = r.stats();
        c.syncs = t.framing.syncs;
        c.bad_headers = t.framing.bad_headers;
        c.too_long = t.framing.too_long;
        c.good = t.blocks.good;
        c.failed = t.blocks.failed;
        c.repeats = t.blocks.repeats;
    }
    unsafe { *out = c };
}

/// The oldest waiting message: its fields into `m`, its text
/// (NUL-terminated, cut to `cap - 1`) into `text`. Returns 1, or 0 when
/// none waits. Each message is given once.
///
/// # Safety
/// `m` points to a `struct sbx_acars_msg`, `text` to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_acars_take(
    m: *mut SbxAcarsMsg,
    text: *mut c_char,
    cap: c_int,
) -> c_int {
    if m.is_null() || text.is_null() || cap <= 0 {
        return 0;
    }
    let q = &mut st().q;
    if q.len == 0 {
        return 0;
    }
    let i = q.head;
    q.head = (q.head + 1) % QUEUE;
    q.len -= 1;
    let (Some(msg), Some(t)) = (q.msgs.get(i), q.texts.get(i)) else {
        return 0;
    };
    let n = (msg.text_len as usize).min(cap as usize - 1);
    let o = unsafe { core::slice::from_raw_parts_mut(text as *mut u8, n + 1) };
    o[..n].copy_from_slice(&t[..n]);
    o[n] = 0;
    unsafe { *m = *msg };
    1
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::f64::consts::PI;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    fn par(c: u8) -> u8 {
        acars::block::with_parity(c)
    }

    /// One block as MSK audio (a small copy of the crate's test
    /// transmitter for the C side).
    fn block(
        addr: &[u8; 7],
        label: &[u8; 2],
        id: u8,
        text: &[u8],
        suffix: u8,
        bad_bcs: bool,
    ) -> Vec<i16> {
        let mut body = vec![b'2'];
        body.extend(addr);
        body.push(0x15);
        body.extend(label);
        body.push(id);
        body.push(0x02);
        body.extend(text);
        body.push(suffix);
        let raw: Vec<u8> = body.iter().map(|&c| par(c)).collect();
        let bcs = acars::crc::bcs(&raw) ^ if bad_bcs { 0x0101 } else { 0 };
        let mut chars = vec![0xffu8; 16];
        chars.extend([b'+', b'*', 0x16, 0x16, 0x01].map(par));
        chars.extend(raw);
        chars.extend(bcs.to_le_bytes());
        chars.extend([par(0x7f), 0xff]);
        let mut a = vec![0i16; 600];
        let (mut last, mut ph) = (true, 0.0f64);
        for c in chars {
            for k in 0..8 {
                let b = c >> k & 1 == 1;
                let f = if b == last { 2400.0 } else { 1200.0 };
                last = b;
                for _ in 0..5 {
                    a.push((7000.0 * ph.sin()) as i16);
                    ph += 2.0 * PI * f / 12_000.0;
                }
            }
        }
        a.extend(vec![0i16; 600]);
        a
    }

    fn take() -> Option<(SbxAcarsMsg, String)> {
        let mut m = SbxAcarsMsg::default();
        let mut t = [0 as c_char; 1000];
        if unsafe { sbx_acars_take(&mut m, t.as_mut_ptr(), 1000) } == 0 {
            return None;
        }
        let s = unsafe { core::ffi::CStr::from_ptr(t.as_ptr()) }
            .to_str()
            .unwrap()
            .to_owned();
        Some((m, s))
    }

    fn cstr(f: &[u8]) -> &[u8] {
        &f[..f.iter().position(|&c| c == 0).unwrap()]
    }

    #[test]
    fn messages_through_the_c_interface() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_acars_init(16_000), -1);
        assert_eq!(sbx_acars_init(12_000), 0);
        let mut a = block(
            b".N123AB",
            b"H1",
            b'3',
            b"M01ADL1234POSN43312W123174,350",
            0x03,
            false,
        );
        a.extend(block(
            b".N123AB",
            b"H1",
            b'4',
            b"M02ADL1234CHECK",
            0x03,
            true,
        ));
        for c in a.chunks(160) {
            unsafe { sbx_acars_push(c.as_ptr(), c.len() as c_int) };
        }
        let (m, text) = take().unwrap();
        assert_eq!(text, "M01ADL1234POSN43312W123174,350");
        assert_eq!(
            (
                cstr(&m.addr),
                cstr(&m.reg),
                cstr(&m.flight),
                cstr(&m.msg_no)
            ),
            (
                &b".N123AB"[..],
                &b"N123AB"[..],
                &b"DL1234"[..],
                &b"M01A"[..]
            )
        );
        assert_eq!(
            (m.mode, m.ack, m.label, m.block_id, m.bcs_ok, m.complete, m.blocks),
            (b'2', 0x15, *b"H1", b'3', 1, 1, 1)
        );
        assert_eq!(
            (m.has_pos, m.lat_mdeg, m.lon_mdeg, m.pos_at),
            (1, 43_312, -123_174, 13)
        );
        assert_eq!(
            (m.text_len as usize, m.parity_errors, m.seq),
            (text.len(), 0, 1)
        );
        let (m, text) = take().unwrap();
        assert_eq!(text, "M02ADL1234CHECK");
        assert_eq!(
            (m.bcs_ok, m.has_pos, m.seq),
            (0, 0, 2),
            "a failed BCS is given as failed"
        );
        assert!(take().is_none());
        let mut c = SbxAcarsCounts::default();
        unsafe { sbx_acars_counts(&mut c) };
        assert_eq!((c.syncs, c.good, c.failed, c.msgs_lost), (2, 1, 1, 0));
        assert_eq!(sbx_acars_state(), 0);
    }

    #[test]
    fn multi_block_flush_queue_overflow_and_null_safety() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_acars_init(12_000), 0);
        let a = block(b".N123AB", b"H1", b'1', b"M01ADL1234FIRST/", 0x17, false);
        unsafe { sbx_acars_push(a.as_ptr(), a.len() as c_int) };
        assert_eq!(sbx_acars_state() & SBX_BUILDING, SBX_BUILDING);
        assert!(take().is_none());
        sbx_acars_flush();
        let (m, text) = take().unwrap();
        assert_eq!(
            (text.as_str(), m.complete, m.bcs_ok),
            ("M01ADL1234FIRST/", 0, 1)
        );
        // Six messages, nobody taking them: the oldest two are dropped.
        for k in 0..6u8 {
            let a = block(b".N123AB", b"5Z", b'0' + k, &[b'A' + k; 12], 0x03, false);
            unsafe { sbx_acars_push(a.as_ptr(), a.len() as c_int) };
        }
        let mut c = SbxAcarsCounts::default();
        unsafe { sbx_acars_counts(&mut c) };
        assert_eq!(c.msgs_lost, 2);
        let (_, t) = take().unwrap();
        assert_eq!(t, "CCCCCCCCCCCC");
        // Cut to the caller's buffer.
        let mut m = SbxAcarsMsg::default();
        let mut t = [1 as c_char; 5];
        assert_eq!(unsafe { sbx_acars_take(&mut m, t.as_mut_ptr(), 5) }, 1);
        assert_eq!(
            unsafe { core::ffi::CStr::from_ptr(t.as_ptr()) }.to_bytes(),
            b"DDDD"
        );
        assert_eq!(m.text_len, 12);
        unsafe {
            sbx_acars_push(core::ptr::null(), 5);
            assert_eq!(sbx_acars_take(core::ptr::null_mut(), t.as_mut_ptr(), 5), 0);
            assert_eq!(sbx_acars_take(&mut m, t.as_mut_ptr(), 0), 0);
            sbx_acars_counts(core::ptr::null_mut());
        }
    }

    const SBX_BUILDING: c_int = 2;

    #[test]
    fn struct_layout_matches_the_header() {
        assert_eq!(core::mem::size_of::<SbxAcarsMsg>(), 60);
        assert_eq!(core::mem::offset_of!(SbxAcarsMsg, mode), 32);
        assert_eq!(core::mem::offset_of!(SbxAcarsMsg, text_len), 42);
        assert_eq!(core::mem::offset_of!(SbxAcarsMsg, lat_mdeg), 48);
        assert_eq!(core::mem::offset_of!(SbxAcarsMsg, seq), 56);
        assert_eq!(core::mem::size_of::<SbxAcarsCounts>(), 28);
    }
}
