//! C interface for CI-V (see `include/shackbox_civ.h`).
//!
//! The firmware gives a table of callbacks into the radio (frequency,
//! mode, PTT state read only, RF POWER knob, S-meter, memories), pushes
//! the bytes received on the CI-V port and sends what `sbx_civ_read`
//! returns. The callbacks have no way to key the radio or to change the
//! transmit switch, power cap or band limits, and the commands that would
//! (PTT, tuner, CW/voice send, VOX, TX power setting, user band edges,
//! every `1A 05` setting write) are answered NG without calling anything.
//! Integers and pointers only; one task.

use civ::command::{Mode, Vfo, VfoOp};
use civ::mem::MemRec;
use civ::responder::{MemRead, Radio, Station};
use core::cell::UnsafeCell;
use core::ffi::{c_int, c_void};

/// One memory channel (C: `struct sbx_civ_mem`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxCivMem {
    pub group: u16,
    pub channel: u16,
    pub freq_hz: u32,
    pub mode: u8,
    pub filter: u8,
    pub data: u8,
    pub select: u8,
    /// Bytes 14-28 of the record as received: duplex/tone, digital
    /// squelch, repeater tone (3), TSQL (3), DTCS (3), DV code squelch,
    /// duplex offset (3). Keep them to write the channel back unchanged.
    pub tones: [u8; 15],
    pub ur: [u8; 8],
    pub r1: [u8; 8],
    pub r2: [u8; 8],
    /// Printable ASCII, space padded.
    pub name: [u8; 16],
}

/// Callbacks into the radio (C: `struct sbx_civ_ops`). Any may be NULL:
/// the command that needs it is answered NG.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxCivOps {
    pub ctx: *mut c_void,
    /// Frequency in Hz of `vfo` (0 selected, 1 unselected); 0 = unknown.
    pub get_freq: Option<unsafe extern "C" fn(ctx: *mut c_void, vfo: c_int) -> u32>,
    /// 1 done, 0 refused.
    pub set_freq: Option<unsafe extern "C" fn(ctx: *mut c_void, vfo: c_int, hz: u32) -> c_int>,
    /// Fill mode code, data (0/1), filter (1-3); 1 done, 0 unknown.
    pub get_mode: Option<
        unsafe extern "C" fn(
            ctx: *mut c_void,
            vfo: c_int,
            mode: *mut c_int,
            data: *mut c_int,
            filter: *mut c_int,
        ) -> c_int,
    >,
    /// `data` -1 keep, `filter` 0 the mode's default. 1 done, 0 refused.
    pub set_mode: Option<
        unsafe extern "C" fn(
            ctx: *mut c_void,
            vfo: c_int,
            mode: c_int,
            data: c_int,
            filter: c_int,
        ) -> c_int,
    >,
    /// 1 transmitting, 0 receiving.
    pub transmitting: Option<unsafe extern "C" fn(ctx: *mut c_void) -> c_int>,
    /// RF POWER knob 0..255.
    pub get_rf_power: Option<unsafe extern "C" fn(ctx: *mut c_void) -> c_int>,
    /// Set the knob; the firmware must clamp it to Max transmit power as
    /// it does the real knob. 1 done, 0 refused.
    pub set_rf_power: Option<unsafe extern "C" fn(ctx: *mut c_void, level: c_int) -> c_int>,
    /// S-meter 0..255.
    pub get_smeter: Option<unsafe extern "C" fn(ctx: *mut c_void) -> c_int>,
    /// 1 found (filled), 0 blank, -1 no such channel.
    pub mem_read: Option<
        unsafe extern "C" fn(
            ctx: *mut c_void,
            group: c_int,
            ch: c_int,
            out: *mut SbxCivMem,
        ) -> c_int,
    >,
    /// 1 done, 0 refused.
    pub mem_write: Option<unsafe extern "C" fn(ctx: *mut c_void, m: *const SbxCivMem) -> c_int>,
    pub mem_clear: Option<unsafe extern "C" fn(ctx: *mut c_void, group: c_int, ch: c_int) -> c_int>,
    /// 0 VFO A, 1 VFO B, 2 A=B, 3 exchange. 1 done, 0 refused.
    pub vfo_op: Option<unsafe extern "C" fn(ctx: *mut c_void, op: c_int) -> c_int>,
    /// 1 split on, 0 off, -1 unknown.
    pub get_split: Option<unsafe extern "C" fn(ctx: *mut c_void) -> c_int>,
    /// 1 done, 0 refused.
    pub set_split: Option<unsafe extern "C" fn(ctx: *mut c_void, on: c_int) -> c_int>,
}

/// Counts (C: `struct sbx_civ_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxCivCounts {
    pub frames: u32,
    pub ok: u32,
    pub unsupported: u32,
    pub refused: u32,
    pub failed: u32,
    pub ignored: u32,
    pub collisions: u32,
    pub junk: u32,
    pub dropped: u32,
}

struct State {
    st: Option<Station>,
    ops: Option<SbxCivOps>,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(State {
    st: None,
    ops: None,
}));

fn g() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

struct CRadio(SbxCivOps);

fn vi(v: Vfo) -> c_int {
    c_int::from(v.byte())
}

fn to_mem(m: &MemRec) -> Option<SbxCivMem> {
    let mut t = [0u8; 15];
    t[0] = m.duplex_tone;
    t[1] = m.dsql;
    t[2..5].copy_from_slice(&m.rtone);
    t[5..8].copy_from_slice(&m.tsql);
    t[8..11].copy_from_slice(&m.dtcs);
    t[11] = m.dv_csql;
    t[12..15].copy_from_slice(&m.offset);
    Some(SbxCivMem {
        group: m.group,
        channel: m.channel,
        freq_hz: u32::try_from(m.freq_hz).ok()?,
        mode: m.mode.code(),
        filter: m.filter,
        data: u8::from(m.data),
        select: m.select,
        tones: t,
        ur: m.ur,
        r1: m.r1,
        r2: m.r2,
        name: m.name,
    })
}

fn from_mem(c: &SbxCivMem) -> Option<MemRec> {
    let mut m = MemRec::simple(
        c.group,
        c.channel,
        u64::from(c.freq_hz),
        Mode::from_code(c.mode)?,
    );
    if !(1..=3).contains(&c.filter) || c.data > 1 || c.select == civ::mem::BLANK {
        return None;
    }
    m.filter = c.filter;
    m.data = c.data == 1;
    m.select = c.select;
    let t = &c.tones;
    m.duplex_tone = t[0];
    m.dsql = t[1];
    m.rtone.copy_from_slice(&t[2..5]);
    m.tsql.copy_from_slice(&t[5..8]);
    m.dtcs.copy_from_slice(&t[8..11]);
    m.dv_csql = t[11];
    m.offset.copy_from_slice(&t[12..15]);
    m.ur = c.ur;
    m.r1 = c.r1;
    m.r2 = c.r2;
    m.name = c.name;
    let printable = |s: &[u8]| s.iter().all(|b| (0x20..0x7F).contains(b));
    (printable(&m.ur) && printable(&m.r1) && printable(&m.r2) && printable(&m.name)).then_some(m)
}

impl Radio for CRadio {
    fn freq(&self, vfo: Vfo) -> Option<u64> {
        let f = self.0.get_freq?;
        // SAFETY: the firmware's callback, called with its own context.
        let hz = unsafe { f(self.0.ctx, vi(vfo)) };
        (hz != 0).then_some(u64::from(hz))
    }
    fn set_freq(&mut self, vfo: Vfo, hz: u64) -> bool {
        let (Some(f), Ok(hz)) = (self.0.set_freq, u32::try_from(hz)) else {
            return false;
        };
        // SAFETY: as above.
        unsafe { f(self.0.ctx, vi(vfo), hz) == 1 }
    }
    fn mode(&self, vfo: Vfo) -> Option<(Mode, bool, u8)> {
        let f = self.0.get_mode?;
        let (mut m, mut d, mut fl) = (0, 0, 0);
        // SAFETY: as above; the pointers are to locals.
        let r = unsafe { f(self.0.ctx, vi(vfo), &mut m, &mut d, &mut fl) };
        if r != 1 || !(1..=3).contains(&fl) || !(0..=1).contains(&d) {
            return None;
        }
        Some((Mode::from_code(u8::try_from(m).ok()?)?, d == 1, fl as u8))
    }
    fn set_mode(&mut self, vfo: Vfo, mode: Mode, data: Option<bool>, filter: Option<u8>) -> bool {
        let Some(f) = self.0.set_mode else {
            return false;
        };
        let d = data.map_or(-1, c_int::from);
        // SAFETY: as above.
        unsafe {
            f(
                self.0.ctx,
                vi(vfo),
                c_int::from(mode.code()),
                d,
                c_int::from(filter.unwrap_or(0)),
            ) == 1
        }
    }
    fn transmitting(&self) -> Option<bool> {
        let f = self.0.transmitting?;
        // SAFETY: as above.
        Some(unsafe { f(self.0.ctx) } != 0)
    }
    fn rf_power(&self) -> Option<u16> {
        let f = self.0.get_rf_power?;
        // SAFETY: as above.
        u16::try_from(unsafe { f(self.0.ctx) }).ok()
    }
    fn set_rf_power(&mut self, level: u16) -> bool {
        let Some(f) = self.0.set_rf_power else {
            return false;
        };
        // SAFETY: as above.
        unsafe { f(self.0.ctx, c_int::from(level)) == 1 }
    }
    fn s_meter(&self) -> Option<u16> {
        let f = self.0.get_smeter?;
        // SAFETY: as above.
        u16::try_from(unsafe { f(self.0.ctx) }).ok()
    }
    fn vfo_op(&mut self, op: VfoOp) -> bool {
        let Some(f) = self.0.vfo_op else { return false };
        let code = match op {
            VfoOp::A => 0,
            VfoOp::B => 1,
            VfoOp::Equalize => 2,
            VfoOp::Exchange => 3,
        };
        // SAFETY: as above.
        unsafe { f(self.0.ctx, code) == 1 }
    }
    fn split(&self) -> Option<bool> {
        let f = self.0.get_split?;
        // SAFETY: as above.
        match unsafe { f(self.0.ctx) } {
            0 => Some(false),
            1 => Some(true),
            _ => None,
        }
    }
    fn set_split(&mut self, on: bool) -> bool {
        let Some(f) = self.0.set_split else {
            return false;
        };
        // SAFETY: as above.
        unsafe { f(self.0.ctx, c_int::from(on)) == 1 }
    }
    fn mem_read(&self, group: u16, channel: u16) -> MemRead {
        let Some(f) = self.0.mem_read else {
            return MemRead::NoSuch;
        };
        let mut c = SbxCivMem::default();
        // SAFETY: as above; `c` is a local.
        match unsafe { f(self.0.ctx, c_int::from(group), c_int::from(channel), &mut c) } {
            1 => {
                c.group = group;
                c.channel = channel;
                from_mem(&c).map_or(MemRead::NoSuch, MemRead::Found)
            }
            0 => MemRead::Blank,
            _ => MemRead::NoSuch,
        }
    }
    fn mem_write(&mut self, rec: &MemRec) -> bool {
        let (Some(f), Some(c)) = (self.0.mem_write, to_mem(rec)) else {
            return false;
        };
        // SAFETY: as above; `c` is a local.
        unsafe { f(self.0.ctx, &c) == 1 }
    }
    fn mem_clear(&mut self, group: u16, channel: u16) -> bool {
        let Some(f) = self.0.mem_clear else {
            return false;
        };
        // SAFETY: as above.
        unsafe { f(self.0.ctx, c_int::from(group), c_int::from(channel)) == 1 }
    }
}

/// Start (or restart) CI-V at address `addr` (0x01..0xDF; the IC-705's
/// default is 0xA4). Clears the counts and the output queue. 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_civ_init(addr: c_int) -> c_int {
    match u8::try_from(addr) {
        Ok(a) if (0x01..=0xDF).contains(&a) => {
            g().st = Some(Station::new(a));
            0
        }
        _ => -1,
    }
}

/// Set the callbacks (copied). NULL removes them: every command is then
/// answered NG.
///
/// # Safety
/// `ops` is NULL or points to a `struct sbx_civ_ops` whose callbacks stay
/// valid until replaced.
#[no_mangle]
pub unsafe extern "C" fn sbx_civ_set_ops(ops: *const SbxCivOps) {
    g().ops = if ops.is_null() {
        None
    } else {
        Some(unsafe { *ops })
    };
}

const NO_OPS: SbxCivOps = SbxCivOps {
    ctx: core::ptr::null_mut(),
    get_freq: None,
    set_freq: None,
    get_mode: None,
    set_mode: None,
    transmitting: None,
    get_rf_power: None,
    set_rf_power: None,
    get_smeter: None,
    mem_read: None,
    mem_write: None,
    mem_clear: None,
    vfo_op: None,
    get_split: None,
    set_split: None,
};

/// Bytes received on the CI-V port.
///
/// # Safety
/// `x` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_civ_push(x: *const u8, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let s = g();
    let mut radio = CRadio(s.ops.unwrap_or(NO_OPS));
    let Some(st) = s.st.as_mut() else { return };
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    st.push(x, &mut radio);
}

/// Is command `cmd` with payload `p` (sub command and data, `n` bytes) on
/// the refused list (`civ::guard::RULES`)? 0 no, else the rule's number
/// from 1. The responder answers those NG itself; this is for other code
/// (a tool or the firmware's own CI-V) that wants the same list.
///
/// # Safety
/// `p` points to `n` bytes (or is NULL with `n` 0).
#[no_mangle]
pub unsafe extern "C" fn sbx_civ_forbidden(cmd: c_int, p: *const u8, n: c_int) -> c_int {
    let Ok(cmd) = u8::try_from(cmd) else { return 0 };
    let payload: &[u8] = if p.is_null() || n <= 0 {
        &[]
    } else {
        unsafe { core::slice::from_raw_parts(p, n as usize) }
    };
    match civ::guard::RULES
        .iter()
        .position(|r| r.matches(cmd, payload))
    {
        Some(i) => c_int::try_from(i + 1).unwrap_or(c_int::MAX),
        None => 0,
    }
}

/// Copy up to `cap` bytes to send out; returns how many.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_civ_read(out: *mut u8, cap: c_int) -> c_int {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    let Some(st) = g().st.as_mut() else { return 0 };
    let o = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    st.read(o) as c_int
}

/// Queue a transceive frame for a frequency change (CI-V Transceive on).
/// 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_civ_transceive_freq(hz: u32) -> c_int {
    let Some(st) = g().st.as_mut() else { return -1 };
    match st.responder.transceive_freq(u64::from(hz)) {
        Some(f) if st.queue(&f) => 0,
        _ => -1,
    }
}

/// Queue a transceive frame for a mode change. 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_civ_transceive_mode(mode: c_int, filter: c_int) -> c_int {
    let Some(st) = g().st.as_mut() else { return -1 };
    let (Some(m), Ok(fl)) = (
        u8::try_from(mode).ok().and_then(Mode::from_code),
        u8::try_from(filter),
    ) else {
        return -1;
    };
    match st.responder.transceive_mode(m, fl) {
        Some(f) if st.queue(&f) => 0,
        _ => -1,
    }
}

/// The counts since `init`.
///
/// # Safety
/// `out` points to a `struct sbx_civ_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_civ_counts(out: *mut SbxCivCounts) {
    if out.is_null() {
        return;
    }
    let c = g().st.as_ref().map_or_else(SbxCivCounts::default, |st| {
        let k = st.responder.counts;
        SbxCivCounts {
            frames: k.frames,
            ok: k.ok,
            unsupported: k.unsupported,
            refused: k.refused,
            failed: k.failed,
            ignored: k.ignored,
            collisions: k.collisions,
            junk: k.junk,
            dropped: st.dropped,
        }
    });
    unsafe { *out = c };
}
