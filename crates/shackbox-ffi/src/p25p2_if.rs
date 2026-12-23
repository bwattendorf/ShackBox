//! C interface to the P25 Phase 2 (TDMA) receive-only follower (see
//! `include/shackbox_p25p2.h`). Feed the FM discriminator to turn it into
//! dibits, hand aligned superframes to the follower, then poll call events
//! and pull the raw voice frames. RECEIVE ONLY: nothing here keys the
//! radio, and encrypted calls are flagged and their voice passed through
//! marked encrypted, never decrypted. The AMBE+2 vocoder is not included.
//! Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use p25p2::burst::DIBITS;
use p25p2::demod::{Demod, Polarity, SyncSearch};
use p25p2::follow::{Event, Follow, BURSTS};
use p25p2::voice::{VoiceFrame, VoiceSink};

/// An event for the screen (32 bytes). Fields a kind does not use are 0.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxP25p2Event {
    /// See `SBX_P25P2_EV_*`.
    pub kind: u8,
    /// Call start: 1 encrypted. Encrypted: the algorithm ID.
    pub flags: u8,
    /// Logical slot (0 or 1) the event is on.
    pub slot: u8,
    pub pad: u8,
    pub group: u16,
    /// Encrypted: the key ID.
    pub kid: u16,
    pub source: u32,
    pub wacn: u32,
    pub sysid: u16,
    pub color: u16,
}

/// Status/counters for the screen (28 bytes).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxP25p2Status {
    pub have_system: u8,
    pub pad: u8,
    pub sysid: u16,
    pub wacn: u32,
    pub color: u16,
    pub pad2: u16,
    pub sacch_ok: u32,
    pub facch_ok: u32,
    pub crc_bad: u32,
    pub rs_bad: u32,
    pub voice_frames: u32,
}

const VRING: usize = 64;

struct VoiceRing {
    bytes: [[u8; 9]; VRING],
    slot: [u8; VRING],
    enc: [u8; VRING],
    head: usize,
    len: usize,
}

impl VoiceRing {
    const fn new() -> Self {
        VoiceRing {
            bytes: [[0; 9]; VRING],
            slot: [0; VRING],
            enc: [0; VRING],
            head: 0,
            len: 0,
        }
    }
    fn pop_index(&self) -> Option<usize> {
        if self.len == 0 {
            None
        } else {
            Some(self.head)
        }
    }
}

impl VoiceSink for VoiceRing {
    fn frame(&mut self, f: &VoiceFrame) {
        let i = (self.head + self.len) % VRING;
        self.bytes[i] = f.to_bytes();
        self.slot[i] = f.slot & 1;
        self.enc[i] = u8::from(f.encrypted);
        if self.len < VRING {
            self.len += 1;
        } else {
            self.head = (self.head + 1) % VRING;
        }
    }
}

struct St {
    demod: Demod,
    follow: Follow,
    voice: VoiceRing,
}

struct Global(UnsafeCell<St>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(St {
    demod: Demod::new(Polarity::Normal),
    follow: Follow::new(),
    voice: VoiceRing::new(),
}));

fn st() -> &'static mut St {
    // SAFETY: one task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Everything back to the start.
#[no_mangle]
pub extern "C" fn sbx_p25p2_init() {
    let s = st();
    s.demod = Demod::new(Polarity::Normal);
    s.follow = Follow::new();
    s.voice = VoiceRing::new();
}

/// Set the system identity (WACN 20-bit, system ID 12-bit, colour code
/// 12-bit), needed to descramble. Normally taken from the Phase 1 control
/// channel that granted the TDMA channel.
#[no_mangle]
pub extern "C" fn sbx_p25p2_set_system(wacn: u32, sysid: u32, color: u32) {
    st().follow.set_system(
        wacn & 0xF_FFFF,
        (sysid & 0xFFF) as u16,
        (color & 0xFFF) as u16,
    );
}

/// Discriminator polarity: 0/anything = normal, 1 = inverted.
#[no_mangle]
pub extern "C" fn sbx_p25p2_set_polarity(p: c_int) {
    st().demod.set_polarity(if p == 1 {
        Polarity::Inverted
    } else {
        Polarity::Normal
    });
}

/// Demodulate `n` discriminator samples (24 kHz, 5 units a Hz) into dibits,
/// written (0..3 each) to `out` up to `max`. Returns the number written.
///
/// # Safety
/// `disc` is NULL or `n` samples; `out` is NULL or `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25p2_demod(
    disc: *const i16,
    n: c_int,
    out: *mut u8,
    max: c_int,
) -> c_int {
    if disc.is_null() || out.is_null() || n <= 0 || max <= 0 {
        return 0;
    }
    let len = usize::try_from(n).unwrap_or(0);
    let cap = usize::try_from(max).unwrap_or(0);
    // SAFETY: per the contract.
    let x = unsafe { core::slice::from_raw_parts(disc, len) };
    let o = unsafe { core::slice::from_raw_parts_mut(out, cap) };
    let s = st();
    let mut w = 0usize;
    for &v in x {
        if let Some(d) = s.demod.push(v) {
            if w < cap {
                o[w] = d;
                w += 1;
            } else {
                break;
            }
        }
    }
    w as c_int
}

/// Find a superframe sync in a dibit buffer: returns the dibit offset at
/// which an aligned superframe begins, or -1 if none is found. A caller that
/// gets a value `k >= 0` can pass the 12*180 dibits starting there to
/// [`sbx_p25p2_superframe`]. (The precise burst phase on a live stream needs
/// the standard's ISCH tables and a radio; see the header.)
///
/// # Safety
/// `dibits` is NULL or `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25p2_find_sync(dibits: *const u8, n: c_int) -> c_int {
    if dibits.is_null() || n <= 0 {
        return -1;
    }
    let len = usize::try_from(n).unwrap_or(0);
    // SAFETY: per the contract.
    let d = unsafe { core::slice::from_raw_parts(dibits, len) };
    // Turn dibits into bits for the sync correlator.
    // (bounded scratch: search only the first part that could hold a sync)
    let mut bits = [0u8; 2 * DIBITS];
    let take = len.min(DIBITS);
    for i in 0..take {
        bits[2 * i] = (d[i] >> 1) & 1;
        bits[2 * i + 1] = d[i] & 1;
    }
    match SyncSearch::find(&bits[..2 * take]) {
        Some((off_bits, _which, _err)) => (off_bits / 2) as c_int,
        None => -1,
    }
}

/// Process one aligned superframe of exactly 12*180 = 2160 dibits. Events
/// and voice frames are queued; poll them with [`sbx_p25p2_event`] and
/// [`sbx_p25p2_voice`]. Returns 1 if accepted, 0 if the length is wrong.
///
/// # Safety
/// `dibits` is NULL or at least `2160` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25p2_superframe(dibits: *const u8, n: c_int) -> c_int {
    let need = BURSTS * DIBITS;
    if dibits.is_null() || (n as usize) < need {
        return 0;
    }
    // SAFETY: per the contract.
    let d = unsafe { core::slice::from_raw_parts(dibits, need) };
    let mut bursts = [[0u8; DIBITS]; BURSTS];
    for (bi, b) in bursts.iter_mut().enumerate() {
        b.copy_from_slice(&d[bi * DIBITS..bi * DIBITS + DIBITS]);
    }
    let s = st();
    s.follow.on_superframe(&bursts, &mut s.voice);
    1
}

/// Event kinds.
pub const EV_CALL_START: u8 = 1;
pub const EV_CALL_UPDATE: u8 = 2;
pub const EV_CALL_END: u8 = 3;
pub const EV_ENCRYPTED: u8 = 4;
pub const EV_SYSTEM: u8 = 5;

/// Next event: 1 and `out` filled, or 0 when none.
///
/// # Safety
/// `out` is NULL or points to one `SbxP25p2Event`.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25p2_event(out: *mut SbxP25p2Event) -> c_int {
    let Some(e) = st().follow.next_event() else {
        return 0;
    };
    let mut v = SbxP25p2Event {
        kind: 0,
        flags: 0,
        slot: 0,
        pad: 0,
        group: 0,
        kid: 0,
        source: 0,
        wacn: 0,
        sysid: 0,
        color: 0,
    };
    match e {
        Event::CallStart {
            slot,
            group,
            source,
            encrypted,
        } => {
            v.kind = EV_CALL_START;
            v.slot = slot;
            v.group = group;
            v.source = source;
            v.flags = u8::from(encrypted);
        }
        Event::CallUpdate {
            slot,
            group,
            source,
        } => {
            v.kind = EV_CALL_UPDATE;
            v.slot = slot;
            v.group = group;
            v.source = source;
        }
        Event::CallEnd { slot, group } => {
            v.kind = EV_CALL_END;
            v.slot = slot;
            v.group = group;
        }
        Event::Encrypted {
            slot,
            algid,
            kid,
            group,
        } => {
            v.kind = EV_ENCRYPTED;
            v.slot = slot;
            v.flags = algid;
            v.kid = kid;
            v.group = group;
        }
        Event::System { wacn, sysid, color } => {
            v.kind = EV_SYSTEM;
            v.wacn = wacn;
            v.sysid = sysid;
            v.color = color;
        }
    }
    if !out.is_null() {
        // SAFETY: per the contract.
        unsafe { out.write(v) };
    }
    1
}

/// Pull the next voice frame: writes 9 bytes (72 bits, MSB first) to `bytes`,
/// the slot to `*slot` and 1/0 encrypted to `*encrypted`. Returns 1 if a
/// frame was returned, 0 when none are queued.
///
/// # Safety
/// `bytes` is NULL or 9 bytes; `slot` and `encrypted` are NULL or one int.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25p2_voice(
    bytes: *mut u8,
    slot: *mut c_int,
    encrypted: *mut c_int,
) -> c_int {
    let s = st();
    let Some(h) = s.voice.pop_index() else {
        return 0;
    };
    let frame = s.voice.bytes[h];
    let sl = s.voice.slot[h];
    let en = s.voice.enc[h];
    s.voice.head = (s.voice.head + 1) % VRING;
    s.voice.len -= 1;
    // SAFETY: per the contract.
    unsafe {
        if !bytes.is_null() {
            core::ptr::copy_nonoverlapping(frame.as_ptr(), bytes, 9);
        }
        if !slot.is_null() {
            slot.write(c_int::from(sl));
        }
        if !encrypted.is_null() {
            encrypted.write(c_int::from(en));
        }
    }
    1
}

/// Fill the status.
///
/// # Safety
/// `out` is NULL or points to one `SbxP25p2Status`.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25p2_status(out: *mut SbxP25p2Status) {
    if out.is_null() {
        return;
    }
    let s = st();
    let f = &s.follow;
    let (have, wacn, sysid, color) = f.system();
    let v = SbxP25p2Status {
        have_system: u8::from(have),
        pad: 0,
        sysid,
        wacn,
        color,
        pad2: 0,
        sacch_ok: f.sacch_ok,
        facch_ok: f.facch_ok,
        crc_bad: f.crc_bad,
        rs_bad: f.rs_bad,
        voice_frames: f.voice_frames,
    };
    // SAFETY: per the contract.
    unsafe { out.write(v) };
}
