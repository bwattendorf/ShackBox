//! C interface for cross-mode reframing (see `include/shackbox_crossmode.h`).
//!
//! The hotspot bridges the radio on one digital-voice mode to a network on
//! another. Where both modes share a vocoder, voice frames move across
//! unchanged; this is the gate and the frame mover. Integers and pointers
//! only, no float. One task: the reframer is a single global.
//!
//! Mode and codec codes match `enum sbx_xmode_mode` / `_codec` in the
//! header.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use crossmode::{Call, Codec, Meta, Mode, Reframer, Relation, VoiceFrame};

// Mode codes (header: enum sbx_xmode_mode).
pub const SBX_XMODE_DMR: i32 = 0;
pub const SBX_XMODE_YSF_DN: i32 = 1;
pub const SBX_XMODE_YSF_VW: i32 = 2;
pub const SBX_XMODE_NXDN: i32 = 3;
pub const SBX_XMODE_DPMR: i32 = 4;
pub const SBX_XMODE_P25P1: i32 = 5;
pub const SBX_XMODE_DSTAR: i32 = 6;
pub const SBX_XMODE_M17: i32 = 7;

// Codec codes (header: enum sbx_xmode_codec).
pub const SBX_XCODEC_AMBE2PLUS_HALF: i32 = 0;
pub const SBX_XCODEC_AMBE_FULL: i32 = 1;
pub const SBX_XCODEC_IMBE: i32 = 2;
pub const SBX_XCODEC_DSTAR_AMBE: i32 = 3;
pub const SBX_XCODEC_CODEC2_3200: i32 = 4;

// relationship() results.
pub const SBX_XMODE_REFRAME: i32 = 0;
pub const SBX_XMODE_TRANSCODE: i32 = 1;

fn mode_from(code: c_int) -> Option<Mode> {
    Some(match code {
        SBX_XMODE_DMR => Mode::Dmr,
        SBX_XMODE_YSF_DN => Mode::YsfDn,
        SBX_XMODE_YSF_VW => Mode::YsfVw,
        SBX_XMODE_NXDN => Mode::Nxdn,
        SBX_XMODE_DPMR => Mode::Dpmr,
        SBX_XMODE_P25P1 => Mode::P25P1,
        SBX_XMODE_DSTAR => Mode::Dstar,
        SBX_XMODE_M17 => Mode::M17,
        _ => return None,
    })
}

fn codec_code(c: Codec) -> i32 {
    match c {
        Codec::Ambe2PlusHalf => SBX_XCODEC_AMBE2PLUS_HALF,
        Codec::AmbeFullRate => SBX_XCODEC_AMBE_FULL,
        Codec::Imbe => SBX_XCODEC_IMBE,
        Codec::DstarAmbe => SBX_XCODEC_DSTAR_AMBE,
        Codec::Codec2_3200 => SBX_XCODEC_CODEC2_3200,
    }
}

fn codec_from(code: c_int) -> Option<Codec> {
    Some(match code {
        SBX_XCODEC_AMBE2PLUS_HALF => Codec::Ambe2PlusHalf,
        SBX_XCODEC_AMBE_FULL => Codec::AmbeFullRate,
        SBX_XCODEC_IMBE => Codec::Imbe,
        SBX_XCODEC_DSTAR_AMBE => Codec::DstarAmbe,
        SBX_XCODEC_CODEC2_3200 => Codec::Codec2_3200,
        _ => return None,
    })
}

/// Metadata (C: `struct sbx_xmode_meta`). `has_*` say whether an ID field
/// is present; a call is present when its length is > 0.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxXmodeMeta {
    pub src_id: u32,
    pub dst_id: u32,
    pub has_src_id: i32,
    pub has_dst_id: i32,
    pub group: i32,
    pub src_call: [u8; 10],
    pub src_call_len: i32,
    pub dst_call: [u8; 10],
    pub dst_call_len: i32,
}

const META_ZERO: SbxXmodeMeta = SbxXmodeMeta {
    src_id: 0,
    dst_id: 0,
    has_src_id: 0,
    has_dst_id: 0,
    group: 0,
    src_call: [0; 10],
    src_call_len: 0,
    dst_call: [0; 10],
    dst_call_len: 0,
};

/// What a mapping could not carry across (C: `struct sbx_xmode_loss`).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxXmodeLoss {
    pub need_src_call: i32,
    pub need_dst_call: i32,
    pub need_src_id: i32,
    pub need_dst_id: i32,
    pub src_id_truncated: i32,
    pub dst_id_truncated: i32,
}

fn meta_to_rust(m: &SbxXmodeMeta) -> Meta {
    let call = |b: &[u8; 10], len: i32| -> Option<Call> {
        let n = len.clamp(0, 10) as usize;
        if n == 0 {
            None
        } else {
            Some(Call::new(b.get(..n).unwrap_or(&[])))
        }
    };
    Meta {
        src_id: if m.has_src_id != 0 {
            Some(m.src_id)
        } else {
            None
        },
        dst_id: if m.has_dst_id != 0 {
            Some(m.dst_id)
        } else {
            None
        },
        src_call: call(&m.src_call, m.src_call_len),
        dst_call: call(&m.dst_call, m.dst_call_len),
        group: m.group != 0,
    }
}

fn meta_to_c(m: &Meta) -> SbxXmodeMeta {
    let mut o = META_ZERO;
    if let Some(id) = m.src_id {
        o.src_id = id;
        o.has_src_id = 1;
    }
    if let Some(id) = m.dst_id {
        o.dst_id = id;
        o.has_dst_id = 1;
    }
    o.group = i32::from(m.group);
    if let Some(c) = m.src_call {
        let t = c.text();
        let n = t.len().min(10);
        if let (Some(dst), Some(src)) = (o.src_call.get_mut(..n), t.get(..n)) {
            dst.copy_from_slice(src);
        }
        o.src_call_len = n as i32;
    }
    if let Some(c) = m.dst_call {
        let t = c.text();
        let n = t.len().min(10);
        if let (Some(dst), Some(src)) = (o.dst_call.get_mut(..n), t.get(..n)) {
            dst.copy_from_slice(src);
        }
        o.dst_call_len = n as i32;
    }
    o
}

struct Global(UnsafeCell<Option<Reframer>>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(None));

fn slot() -> &'static mut Option<Reframer> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Reframe-only (0) or needs-transcode (1) for a source/destination pair;
/// -1 if a mode code is unknown.
#[no_mangle]
pub extern "C" fn sbx_xmode_relationship(src: c_int, dst: c_int) -> c_int {
    match (mode_from(src), mode_from(dst)) {
        (Some(a), Some(b)) => match crossmode::relationship(a, b) {
            Relation::ReframeOnly => SBX_XMODE_REFRAME,
            Relation::NeedsTranscode => SBX_XMODE_TRANSCODE,
        },
        _ => -1,
    }
}

/// A mode's vocoder code, or -1 for an unknown mode.
#[no_mangle]
pub extern "C" fn sbx_xmode_codec(mode: c_int) -> c_int {
    mode_from(mode).map_or(-1, |m| codec_code(m.codec()))
}

/// Bytes in one channel frame of a vocoder, or -1 for an unknown codec.
#[no_mangle]
pub extern "C" fn sbx_xmode_frame_len(codec: c_int) -> c_int {
    codec_from(codec).map_or(-1, |c| c.frame_len() as c_int)
}

/// Voice frames a caller should group into one on-air frame of a mode,
/// or -1 for an unknown mode.
#[no_mangle]
pub extern "C" fn sbx_xmode_frames_per_group(mode: c_int) -> c_int {
    mode_from(mode).map_or(-1, |m| m.frames_per_group() as c_int)
}

/// Open (or re-open) the reframer from `src` to `dst`. 0 on success, -1 on
/// an unknown mode, -2 if the pair needs transcoding (not opened).
#[no_mangle]
pub extern "C" fn sbx_xmode_open(src: c_int, dst: c_int) -> c_int {
    let (a, b) = match (mode_from(src), mode_from(dst)) {
        (Some(a), Some(b)) => (a, b),
        _ => return -1,
    };
    match Reframer::new(a, b) {
        Ok(r) => {
            *slot() = Some(r);
            0
        }
        Err(_) => {
            *slot() = None;
            -2
        }
    }
}

/// Close the reframer.
#[no_mangle]
pub extern "C" fn sbx_xmode_close() {
    *slot() = None;
}

/// Push one source voice frame of `n` channel bytes. 0 ok, -1 no reframer,
/// -2 wrong byte count for the source vocoder.
///
/// # Safety
/// `bytes` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_xmode_push(bytes: *const u8, n: c_int) -> c_int {
    let r = match slot() {
        Some(r) => r,
        None => return -1,
    };
    if bytes.is_null() || n < 0 {
        return -2;
    }
    let src = unsafe { core::slice::from_raw_parts(bytes, n as usize) };
    match VoiceFrame::new(r.src().codec(), src) {
        Ok(f) => match r.push(&f) {
            Ok(()) => 0,
            Err(_) => -2,
        },
        Err(_) => -2,
    }
}

// Copy up to `n` frames into the C buffer (frame bytes concatenated).
// Returns frames written, or -1 if the buffer is too small for them.
unsafe fn emit(frames: &[VoiceFrame], out: *mut u8, cap: c_int) -> c_int {
    if out.is_null() || cap < 0 {
        return -1;
    }
    let need: usize = frames.iter().map(|f| f.bytes().len()).sum();
    if need > cap as usize {
        return -1;
    }
    let dst = unsafe { core::slice::from_raw_parts_mut(out, need) };
    let mut off = 0usize;
    for f in frames {
        let b = f.bytes();
        let end = off + b.len();
        if let Some(d) = dst.get_mut(off..end) {
            d.copy_from_slice(b);
            off = end;
        }
    }
    frames.len() as c_int
}

/// If a whole destination group is ready, write its frames' channel bytes
/// (concatenated) into `out` (capacity `cap` bytes) and return the number
/// of frames. 0 if not enough frames waiting; -1 no reframer or `out` too
/// small.
///
/// # Safety
/// `out` points to `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_xmode_take_group(out: *mut u8, cap: c_int) -> c_int {
    let r = match slot() {
        Some(r) => r,
        None => return -1,
    };
    let g = r.group_len();
    // Not enough frames waiting: nothing is drained, nothing is written.
    if r.pending() < g {
        return 0;
    }
    // A group is ready: refuse a bad output BEFORE draining, so frames are
    // never lost to a too-small or null buffer.
    let need = g * r.dst().codec().frame_len();
    if out.is_null() || cap < 0 || (cap as usize) < need {
        return -1;
    }
    let mut buf = [EMPTY_OUT; crossmode::RING];
    let slice = match buf.get_mut(..g) {
        Some(s) => s,
        None => return -1,
    };
    match r.take_group(slice) {
        Ok(k) => unsafe { emit(buf.get(..k).unwrap_or(&[]), out, cap) },
        Err(_) => -1,
    }
}

/// Write every waiting frame (a short final group) into `out`. Returns the
/// number of frames; -1 no reframer or `out` too small.
///
/// # Safety
/// `out` points to `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_xmode_flush(out: *mut u8, cap: c_int) -> c_int {
    let r = match slot() {
        Some(r) => r,
        None => return -1,
    };
    // Refuse a bad output before draining, so waiting frames are not lost.
    let need = r.pending() * r.dst().codec().frame_len();
    if out.is_null() || cap < 0 || (cap as usize) < need {
        return -1;
    }
    let mut buf = [EMPTY_OUT; crossmode::RING];
    match r.flush(&mut buf) {
        Ok(k) => unsafe { emit(buf.get(..k).unwrap_or(&[]), out, cap) },
        Err(_) => -1,
    }
}

const EMPTY_OUT: VoiceFrame = VoiceFrame::placeholder();

/// Frames waiting in the FIFO, or -1 if no reframer.
#[no_mangle]
pub extern "C" fn sbx_xmode_pending() -> c_int {
    slot().as_ref().map_or(-1, |r| r.pending() as c_int)
}

/// Frames dropped because the FIFO filled, or -1 if no reframer.
#[no_mangle]
pub extern "C" fn sbx_xmode_dropped() -> c_int {
    slot().as_ref().map_or(-1, |r| r.dropped() as c_int)
}

/// Map a source stream's metadata to the open reframer's destination mode
/// and keep it. -1 if no reframer.
///
/// # Safety
/// `m` points to a `struct sbx_xmode_meta`.
#[no_mangle]
pub unsafe extern "C" fn sbx_xmode_push_meta(m: *const SbxXmodeMeta) -> c_int {
    let r = match slot() {
        Some(r) => r,
        None => return -1,
    };
    if m.is_null() {
        return -1;
    }
    let src = meta_to_rust(unsafe { &*m });
    r.push_meta(&src);
    0
}

/// Read back the mapped destination metadata. -1 if no reframer.
///
/// # Safety
/// `out` points to a `struct sbx_xmode_meta`.
#[no_mangle]
pub unsafe extern "C" fn sbx_xmode_meta(out: *mut SbxXmodeMeta) -> c_int {
    let r = match slot() {
        Some(r) => r,
        None => return -1,
    };
    if out.is_null() {
        return -1;
    }
    unsafe { *out = meta_to_c(r.meta()) };
    0
}

/// Read back what the mapping could not carry across. -1 if no reframer.
///
/// # Safety
/// `out` points to a `struct sbx_xmode_loss`.
#[no_mangle]
pub unsafe extern "C" fn sbx_xmode_loss(out: *mut SbxXmodeLoss) -> c_int {
    let r = match slot() {
        Some(r) => r,
        None => return -1,
    };
    if out.is_null() {
        return -1;
    }
    let l = r.loss();
    unsafe {
        *out = SbxXmodeLoss {
            need_src_call: i32::from(l.need_src_call),
            need_dst_call: i32::from(l.need_dst_call),
            need_src_id: i32::from(l.need_src_id),
            need_dst_id: i32::from(l.need_dst_id),
            src_id_truncated: i32::from(l.src_id_truncated),
            dst_id_truncated: i32::from(l.dst_id_truncated),
        }
    };
    0
}
