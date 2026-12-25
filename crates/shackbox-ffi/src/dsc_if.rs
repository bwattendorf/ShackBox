//! C interface for marine DSC receive (see `include/shackbox_dsc.h`).
//!
//! Audio from the SSB/FM path (8000, 12000 or 16000 Hz) is pushed in;
//! finished calls (error check passed) wait in a small ring to be polled.
//! Receive only: nothing here transmits. Integers and pointers only; one
//! task. The state lives in memory the caller lends while the DSC page is
//! open (`sbx_dsc_work_init` / `sbx_dsc_work_done`), not a static.

use core::ffi::{c_int, c_void};
use core::sync::atomic::{AtomicPtr, Ordering};
use dsc::demod::Channel;
use dsc::message::Call;
use dsc::rx::Receiver;

use crate::work;

/// None-marker for a telecommand field (no valid telecommand is 255).
pub const DSC_NONE: u8 = 255;

const RING: usize = 4;

/// A finished DSC call (C: `struct sbx_dsc_call`). Digits are 0..=9.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxDscCall {
    /// Format specifier (112 distress, 116 all ships, 114 group, 102 area,
    /// 120 individual, 123 individual auto).
    pub format: u8,
    /// Category (100/106/108/110/112), or 255 if the format carries none.
    pub category: u8,
    /// 1 if `address` holds a called station/group MMSI.
    pub has_address: u8,
    /// The called MMSI's nine digits (valid when has_address).
    pub address: [u8; 9],
    /// 1 if `self_id` holds the sender's MMSI.
    pub has_self_id: u8,
    /// The sender MMSI's nine digits.
    pub self_id: [u8; 9],
    /// Distress: nature of distress (Table 10), or 255.
    pub nature: u8,
    /// Distress position: 1 valid, 2 "no position sent", 0 none.
    pub position: u8,
    pub quadrant: u8,
    pub lat_deg: u8,
    pub lat_min: u8,
    pub lon_deg: u16,
    pub lon_min: u8,
    /// Distress time: 1 valid, 2 "no time sent", 0 none.
    pub have_time: u8,
    pub hour: u8,
    pub minute: u8,
    /// First / second telecommand, or 255.
    pub telecommand1: u8,
    pub telecommand2: u8,
    /// End-of-sequence (117 RQ, 122 BQ, 127 EOS).
    pub eos: u8,
    /// 1: error check passed (always 1 here, kept for the ABI).
    pub ecc_ok: u8,
    /// Body characters repaired from the RX copy.
    pub repaired: u8,
    /// Body characters lost (both copies mutilated).
    pub lost: u8,
    /// Raw message characters (frequency/channel or distress subsequent).
    pub message_len: u8,
    pub message: [u8; dsc::message::MESSAGE_MAX],
    /// The 5 characters of a geographic area (area calls), else zero.
    pub area: [u8; 5],
    /// Counts calls since `rx_init`.
    pub seq: u32,
}

fn convert(c: &Call, seq: u32) -> SbxDscCall {
    let mut out = SbxDscCall {
        format: c.format,
        category: c.category.unwrap_or(DSC_NONE),
        nature: c.nature.unwrap_or(DSC_NONE),
        telecommand1: c.telecommand1.unwrap_or(DSC_NONE),
        telecommand2: c.telecommand2.unwrap_or(DSC_NONE),
        eos: c.eos,
        ecc_ok: c.ecc_ok as u8,
        repaired: c.repaired,
        lost: c.lost,
        message_len: c.message_len,
        seq,
        ..Default::default()
    };
    if let Some(m) = c.address {
        out.has_address = 1;
        out.address = m.nine();
    }
    if let Some(m) = c.self_id {
        out.has_self_id = 1;
        out.self_id = m.nine();
    }
    if let Some(p) = c.position {
        out.position = if p.have { 1 } else { 2 };
        out.quadrant = p.quadrant;
        out.lat_deg = p.lat_deg;
        out.lat_min = p.lat_min;
        out.lon_deg = p.lon_deg;
        out.lon_min = p.lon_min;
    }
    if let Some(t) = c.time {
        out.have_time = if t.have { 1 } else { 2 };
        out.hour = t.hour;
        out.minute = t.minute;
    }
    if let Some(a) = c.area {
        out.area = a;
    }
    let n = c.message_len as usize;
    out.message[..n].copy_from_slice(&c.message[..n]);
    out
}

struct Sink {
    ring: [SbxDscCall; RING],
    head: usize,
    len: usize,
    seq: u32,
    lost: u32,
}

impl Sink {
    fn take(&mut self, c: Call) {
        self.seq = self.seq.wrapping_add(1);
        let call = convert(&c, self.seq);
        if self.len < RING {
            self.ring[(self.head + self.len) % RING] = call;
            self.len += 1;
        } else {
            // Drop the oldest unread call for the newest.
            self.ring[self.head] = call;
            self.head = (self.head + 1) % RING;
            self.lost = self.lost.wrapping_add(1);
        }
    }
}

struct State {
    rx: Option<Receiver>,
    out: Sink,
}

const TAG: u32 = 0x4453_4300; // "DSC\0"

static WORK: AtomicPtr<c_void> = AtomicPtr::new(core::ptr::null_mut());

const fn empty_sink() -> Sink {
    Sink {
        ring: [EMPTY; RING],
        head: 0,
        len: 0,
        seq: 0,
        lost: 0,
    }
}

const EMPTY: SbxDscCall = SbxDscCall {
    format: 0,
    category: 0,
    has_address: 0,
    address: [0; 9],
    has_self_id: 0,
    self_id: [0; 9],
    nature: 0,
    position: 0,
    quadrant: 0,
    lat_deg: 0,
    lat_min: 0,
    lon_deg: 0,
    lon_min: 0,
    have_time: 0,
    hour: 0,
    minute: 0,
    telecommand1: 0,
    telecommand2: 0,
    eos: 0,
    ecc_ok: 0,
    repaired: 0,
    lost: 0,
    message_len: 0,
    message: [0; dsc::message::MESSAGE_MAX],
    area: [0; 5],
    seq: 0,
};

/// Bytes of RAM the state takes when lent.
pub const RAM_BYTES: usize = work::size::<State>() as usize;

#[inline(never)]
fn st() -> Option<&'static mut State> {
    // SAFETY: WORK is null or the area given to sbx_dsc_work_init, the
    // caller's until sbx_dsc_work_done (which clears WORK first); one task.
    unsafe { work::get::<State>(WORK.load(Ordering::Acquire), TAG) }
}

/// Bytes `sbx_dsc_work_init` needs for the state (any alignment).
#[no_mangle]
pub extern "C" fn sbx_dsc_work_size() -> u32 {
    work::size::<State>()
}

/// Lend `mem` (`len` bytes, the caller's until `sbx_dsc_work_done`) for the
/// DSC state: no receiver yet (call `sbx_dsc_rx_init`). Returns 0; -1 NULL,
/// -2 too small, -3 an area is lent already.
///
/// # Safety
/// `mem` is NULL or `len` writable bytes nothing else uses until
/// `sbx_dsc_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dsc_work_init(mem: *mut c_void, len: u32) -> c_int {
    if st().is_some() {
        return -3;
    }
    // SAFETY: the caller's memory, as promised.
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

/// Take the DSC work area back: every call after this does nothing until
/// the next `sbx_dsc_work_init`.
#[no_mangle]
pub extern "C" fn sbx_dsc_work_done() {
    let mem = WORK.swap(core::ptr::null_mut(), Ordering::AcqRel);
    // SAFETY: mem is null or the area given to sbx_dsc_work_init.
    unsafe { work::done::<State>(mem, TAG) };
}

/// Start (or restart) the receiver. `channel` 0 = MF/HF (100 Bd), 1 = VHF
/// channel 70 (1200 Bd); `rate_hz` 8000/12000/16000; `center_hz` the audio
/// frequency half-way between the tones (1700 for standard DSC). Everything
/// decoded so far is forgotten. 0, or -1 for values it does not take.
#[no_mangle]
pub extern "C" fn sbx_dsc_rx_init(channel: c_int, rate_hz: c_int, center_hz: c_int) -> c_int {
    let ch = match channel {
        0 => Channel::Mf,
        1 => Channel::Vhf,
        _ => return -1,
    };
    if rate_hz <= 0 || center_hz <= 0 {
        return -1;
    }
    let Some(r) = Receiver::new(ch, rate_hz as u32, center_hz as u32) else {
        return -1;
    };
    let Some(s) = st() else { return -1 };
    s.rx = Some(r);
    s.out = empty_sink();
    0
}

/// Audio in.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_dsc_rx_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let Some(State { rx, out }) = st() else {
        return;
    };
    let Some(r) = rx.as_mut() else { return };
    // SAFETY: n samples, as promised.
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    r.push(x, &mut |c| out.take(c));
}

/// Take the oldest waiting call into `out`. Returns 1 if one was copied, 0
/// if none are waiting.
///
/// # Safety
/// `out` points to a `struct sbx_dsc_call`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dsc_rx_poll(out: *mut SbxDscCall) -> c_int {
    if out.is_null() {
        return 0;
    }
    let Some(st) = st() else { return 0 };
    let s = &mut st.out;
    if s.len == 0 {
        return 0;
    }
    let call = s.ring[s.head];
    s.head = (s.head + 1) % RING;
    s.len -= 1;
    // SAFETY: out is a writable sbx_dsc_call, as promised.
    unsafe { out.write(call) };
    1
}

/// Bit 0: in step with a DSC grid (phasing/data). 0 before `rx_init`.
#[no_mangle]
pub extern "C" fn sbx_dsc_rx_state() -> c_int {
    st().and_then(|s| s.rx.as_ref())
        .map_or(0, |r| r.phased() as c_int)
}

/// The AFC's correction, Hz (positive: the signal is higher).
#[no_mangle]
pub extern "C" fn sbx_dsc_rx_afc() -> c_int {
    st().and_then(|s| s.rx.as_ref()).map_or(0, |r| {
        let v = r.afc_hz();
        (if v < 0.0 { v - 0.5 } else { v + 0.5 }) as c_int
    })
}

/// Phasing locks since `rx_init`.
#[no_mangle]
pub extern "C" fn sbx_dsc_rx_syncs() -> c_int {
    st().and_then(|s| s.rx.as_ref())
        .map_or(0, |r| r.syncs().min(c_int::MAX as u32) as c_int)
}

/// Calls decoded (error check passed) since `rx_init`.
#[no_mangle]
pub extern "C" fn sbx_dsc_rx_calls() -> c_int {
    st().and_then(|s| s.rx.as_ref())
        .map_or(0, |r| r.calls().min(c_int::MAX as u32) as c_int)
}
