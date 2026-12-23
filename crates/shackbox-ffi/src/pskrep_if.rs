//! C interface for PSKReporter spotting (see `include/shackbox_pskreport.h`).
//!
//! The reporter lives in memory the caller lends (from its heap while
//! reporting is on, say), not in a static: `sbx_psk_rep_work_size` says how
//! many bytes for a queue of the caller's length, `sbx_psk_rep_work_init`
//! makes it there, each `*_in` call names that memory, and
//! `sbx_psk_rep_work_done` marks it unused before the caller frees it. The
//! decoders' results go in with `sbx_psk_rep_add_in`; the network task
//! calls `sbx_psk_rep_poll_in` and sends what it returns as one UDP
//! datagram to report.pskreporter.info port 4739 (always from the same
//! source port). OFF until `sbx_psk_rep_enable_in(.., 1, ..)`. Integers
//! and pointers only; one task.

use core::ffi::{c_char, c_int, c_void, CStr};
use core::mem::{align_of, size_of};
use pskreport::encode;
use pskreport::grid;
use pskreport::report::{Core, Heard, Mode, Parts, Refused, Seen, Spot, QUEUE};

use crate::work;

/// No SNR measured (for `snr_db`).
pub const SBX_PSK_REP_NO_SNR: c_int = -1000;
/// Bad arguments or text.
const E_ARGS: c_int = -10;
/// What the `*_in` functions returning an int give for a `work` not made
/// by `sbx_psk_rep_work_init` (or after `sbx_psk_rep_work_done`), except
/// `sbx_psk_rep_enabled_in` (0, off) and `sbx_psk_rep_due_in_in` (-1, as
/// while off); those returning nothing do nothing.
pub const SBX_PSK_REP_BAD_WORK: c_int = -12;
/// Most queue places a work may have (more would never be used).
pub const SBX_PSK_REP_QUEUE_MAX: c_int = QUEUE as c_int;
/// Most calls a work's duplicate memory may hold.
pub const SBX_PSK_REP_SEEN_MAX: c_int = 1024;

const TAG: u32 = 0x5053_4b52; // "PSKR"

/// The part of a work before its two arrays (the queue, then the calls).
#[repr(C)]
struct Head {
    core: Core,
    nq: u16,
    ns: u16,
}

fn counts(queue: c_int, seen: c_int) -> Option<(usize, usize)> {
    let q = usize::try_from(queue)
        .ok()
        .filter(|&q| (1..=QUEUE).contains(&q))?;
    let s = usize::try_from(seen)
        .ok()
        .filter(|&s| s >= 1 && s <= SBX_PSK_REP_SEEN_MAX as usize)?;
    Some((q, s))
}

/// Bytes the two arrays take after the head, with room to align each.
const fn tail(nq: usize, ns: usize) -> usize {
    nq * size_of::<Spot>() + align_of::<Spot>() - 1 + ns * size_of::<Seen>() + align_of::<Seen>()
        - 1
}

fn need(nq: usize, ns: usize) -> u32 {
    work::size::<Head>().saturating_add(u32::try_from(tail(nq, ns)).unwrap_or(u32::MAX))
}

/// Byte offsets from `base` of the queue and the call memory that follow a
/// head ending at address `end`.
fn offsets(base: usize, end: usize, nq: usize) -> (usize, usize) {
    let q = end + (end.wrapping_neg() & (align_of::<Spot>() - 1));
    let after = q + nq * size_of::<Spot>();
    let s = after + (after.wrapping_neg() & (align_of::<Seen>() - 1));
    (q - base, s - base)
}

/// Run `f` on `work`'s reporter, or give `bad`.
///
/// # Safety
/// `work` is null or an area given to `sbx_psk_rep_work_init` (and not
/// freed); one task.
unsafe fn on<R>(work: *mut c_void, bad: R, f: impl FnOnce(&mut Parts<'_>) -> R) -> R {
    // SAFETY: as the caller promises.
    let Some(head) = (unsafe { work::get::<Head>(work, TAG) }) else {
        return bad;
    };
    let (nq, ns) = (usize::from(head.nq), usize::from(head.ns));
    let end = (head as *mut Head as usize) + size_of::<Head>();
    let (qo, so) = offsets(work as usize, end, nq);
    let base = work.cast::<u8>();
    // SAFETY: init placed nq spots and ns calls at these offsets, inside
    // the caller's memory (need() allows for both alignments), apart from
    // the head and from each other.
    let (queue, seen) = unsafe {
        (
            core::slice::from_raw_parts_mut(base.add(qo).cast::<Spot>(), nq),
            core::slice::from_raw_parts_mut(base.add(so).cast::<Seen>(), ns),
        )
    };
    let mut p = Parts::new(&mut head.core, queue, seen);
    f(&mut p)
}

/// Bytes `sbx_psk_rep_work_init` needs for a queue of `queue` spots
/// (1..SBX_PSK_REP_QUEUE_MAX) and a memory of `seen` calls
/// (1..SBX_PSK_REP_SEEN_MAX); 0 for counts out of range.
#[no_mangle]
pub extern "C" fn sbx_psk_rep_work_size(queue: c_int, seen: c_int) -> u32 {
    counts(queue, seen).map_or(0, |(q, s)| need(q, s))
}

/// Make a reporter in `mem` (`len` bytes, any alignment; the caller's until
/// `sbx_psk_rep_work_done`): OFF, no station, `seed` from the radio's random
/// source. 0, or -1 `mem` is NULL, -2 `len` under
/// `sbx_psk_rep_work_size(queue, seen)`, -10 counts out of range (nothing
/// written but on 0).
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_work_init(
    mem: *mut c_void,
    len: u32,
    queue: c_int,
    seen: c_int,
    seed: u32,
) -> c_int {
    let Some((nq, ns)) = counts(queue, seen) else {
        return E_ARGS;
    };
    if mem.is_null() {
        return work::WORK_NULL;
    }
    if len < need(nq, ns) {
        return work::WORK_SMALL;
    }
    let base = mem as usize;
    // SAFETY: the caller's len bytes, at least need(nq, ns): the head and
    // both arrays fit at their aligned places (as `on` finds them).
    unsafe {
        work::place::<Head>(mem, len, TAG, |p| {
            p.write(Head {
                core: Core::new(seed),
                // counts() keeps both at or under 1024.
                nq: nq as u16,
                ns: ns as u16,
            });
            let (qo, so) = offsets(base, p as usize + size_of::<Head>(), nq);
            let b = mem.cast::<u8>();
            let q = b.add(qo).cast::<Spot>();
            for i in 0..nq {
                q.add(i).write(Spot::NONE);
            }
            let s = b.add(so).cast::<Seen>();
            for i in 0..ns {
                s.add(i).write(Seen::NONE);
            }
        })
    }
}

/// Mark `work` unused (later calls with it are refused); the caller may
/// then free it. Everything in it is gone.
///
/// # Safety
/// `work` is null or an area given to `sbx_psk_rep_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<Head>(work, TAG) }
}

fn code(r: Refused) -> c_int {
    match r {
        Refused::Off => -1,
        Refused::NoStation => -2,
        Refused::BadCall => -3,
        Refused::BadGrid => -4,
        Refused::BadFreq => -5,
        Refused::BadTime => -6,
        Refused::Duplicate => -7,
        Refused::Full => -8,
        Refused::BadText => E_ARGS,
    }
}

/// # Safety
/// `p` is NULL or NUL-terminated.
unsafe fn text<'a>(p: *const c_char) -> Option<&'a str> {
    if p.is_null() {
        return None;
    }
    // SAFETY: NUL-terminated.
    unsafe { CStr::from_ptr(p) }.to_str().ok()
}

/// The operator's call, locator (4 or 6 characters), antenna text (NULL
/// or "" for none, at most 64) and software name and version (at most
/// 32). 0, or -3 bad call, -4 bad locator, -10 bad text, -12 bad work.
///
/// # Safety
/// `work` as for `sbx_psk_rep_work_done`; each string is NULL or
/// NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_set_station_in(
    work: *mut c_void,
    call: *const c_char,
    grid: *const c_char,
    antenna: *const c_char,
    software: *const c_char,
) -> c_int {
    // SAFETY: as documented.
    let (Some(c), Some(g), Some(s)) = (unsafe { text(call) }, unsafe { text(grid) }, unsafe {
        text(software)
    }) else {
        // SAFETY: as documented.
        return unsafe { on(work, SBX_PSK_REP_BAD_WORK, |_| E_ARGS) };
    };
    // SAFETY: as documented.
    let a = unsafe { text(antenna) }.unwrap_or("");
    // SAFETY: as documented.
    unsafe {
        on(work, SBX_PSK_REP_BAD_WORK, |p| {
            match p.core().set_station(c, g, a, s) {
                Ok(()) => 0,
                Err(e) => code(e),
            }
        })
    }
}

/// Turn reporting on (1) or off (0). Off drops everything waiting.
///
/// # Safety
/// `work` as for `sbx_psk_rep_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_enable_in(work: *mut c_void, on_: c_int, mono_s: u32) {
    // SAFETY: as documented.
    unsafe { on(work, (), |p| p.enable(on_ != 0, mono_s)) }
}

/// 1 while reporting is on (0 for a bad work).
///
/// # Safety
/// `work` as for `sbx_psk_rep_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_enabled_in(work: *mut c_void) -> c_int {
    // SAFETY: as documented.
    unsafe { on(work, 0, |p| c_int::from(p.core().enabled())) }
}

/// Mark records as test transmissions (1) or not (0).
///
/// # Safety
/// `work` as for `sbx_psk_rep_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_set_test_in(work: *mut c_void, on_: c_int) {
    // SAFETY: as documented.
    unsafe { on(work, (), |p| p.core().set_test(on_ != 0)) }
}

/// Send SNRs with the non-standard descriptor (1). Only with PSKReporter's
/// agreement; 0 by default.
///
/// # Safety
/// `work` as for `sbx_psk_rep_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_set_snr_template_in(work: *mut c_void, on_: c_int) {
    // SAFETY: as documented.
    unsafe { on(work, (), |p| p.core().set_snr_template(on_ != 0)) }
}

/// Send the record format descriptors again (new socket or network).
///
/// # Safety
/// `work` as for `sbx_psk_rep_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_force_templates_in(work: *mut c_void) {
    // SAFETY: as documented.
    unsafe { on(work, (), |p| p.core().force_templates()) }
}

/// A station heard: its call, its locator (NULL or "" if the decode had
/// none), frequency in Hz, mode (SBX_PSK_REP_*), SNR in dB or
/// SBX_PSK_REP_NO_SNR, and the Unix time the transmission STARTED (the
/// slot start). 0, or -1 off, -2 no station, -3 bad call, -4 bad
/// locator, -5 bad frequency, -6 bad time, -7 duplicate, -8 full,
/// -9 bad mode, -10 bad text, -12 bad work.
///
/// # Safety
/// `work` as for `sbx_psk_rep_work_done`; `call` is NUL-terminated;
/// `grid` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_add_in(
    work: *mut c_void,
    mono_s: u32,
    call: *const c_char,
    grid: *const c_char,
    freq_hz: u32,
    mode: c_int,
    snr_db: c_int,
    start_unix: u32,
) -> c_int {
    // SAFETY: as documented.
    if !unsafe { work::has::<Head>(work, TAG) } {
        return SBX_PSK_REP_BAD_WORK;
    }
    let Some(mode) = Mode::from_code(mode) else {
        return -9;
    };
    // SAFETY: as documented.
    let Some(call) = (unsafe { text(call) }) else {
        return E_ARGS;
    };
    let grid = if grid.is_null() {
        None
    } else {
        // SAFETY: as documented.
        match unsafe { text(grid) } {
            Some(g) => Some(g),
            None => return E_ARGS,
        }
    };
    let snr = if snr_db == SBX_PSK_REP_NO_SNR {
        None
    } else {
        Some(snr_db.clamp(i32::from(i16::MIN), i32::from(i16::MAX)) as i16)
    };
    let h = Heard {
        call,
        grid,
        freq_hz,
        mode,
        snr,
        start: start_unix,
    };
    // SAFETY: as documented.
    unsafe {
        on(work, SBX_PSK_REP_BAD_WORK, |p| match p.add(mono_s, &h) {
            Ok(()) => 0,
            Err(e) => code(e),
        })
    }
}

/// When a datagram is due, write it to `out` (at most `cap` bytes; give
/// 1400) and return its length: send it as one UDP datagram. 0: nothing
/// now. -11: `cap` too small, -10 bad arguments, -12 bad work. `unix_s` is
/// the radio's real time; while it is unknown (before 2024) nothing is
/// sent.
///
/// # Safety
/// `work` as for `sbx_psk_rep_work_done`; `out` points to `cap` writable
/// bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_poll_in(
    work: *mut c_void,
    mono_s: u32,
    unix_s: u32,
    out: *mut u8,
    cap: u32,
) -> c_int {
    // SAFETY: as documented.
    if !unsafe { work::has::<Head>(work, TAG) } {
        return SBX_PSK_REP_BAD_WORK;
    }
    if out.is_null() {
        return E_ARGS;
    }
    let Ok(cap) = usize::try_from(cap) else {
        return E_ARGS;
    };
    // SAFETY: `out` points to `cap` bytes.
    let buf = unsafe { core::slice::from_raw_parts_mut(out, cap) };
    // SAFETY: as documented.
    unsafe {
        on(work, SBX_PSK_REP_BAD_WORK, |p| {
            match p.poll(mono_s, unix_s, buf) {
                Ok(n) => c_int::try_from(n).unwrap_or(-11),
                Err(encode::Error::TooSmall) => -11,
                Err(encode::Error::BadString) => E_ARGS,
            }
        })
    }
}

/// Seconds until the next send may happen (0 when due), -1 while off (and
/// for a bad work).
///
/// # Safety
/// `work` as for `sbx_psk_rep_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_due_in_in(work: *mut c_void, mono_s: u32) -> c_int {
    // SAFETY: as documented.
    unsafe {
        on(work, -1, |p| match p.core().due_in(mono_s) {
            Some(s) => c_int::try_from(s).unwrap_or(c_int::MAX),
            None => -1,
        })
    }
}

/// Counters (layout in the header).
#[repr(C)]
pub struct SbxPskRepStats {
    pub queued: u32,
    pub accepted: u32,
    pub duplicates: u32,
    pub dropped_full: u32,
    pub dropped_old: u32,
    pub sent_records: u32,
    pub datagrams: u32,
}

/// Fill `out` with the counters. 0, or -10, -12 bad work.
///
/// # Safety
/// `work` as for `sbx_psk_rep_work_done`; `out` is NULL or points to an
/// `sbx_psk_rep_stats`.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_stats_in(
    work: *mut c_void,
    out: *mut SbxPskRepStats,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { on(work, None, |p| Some(p.core().stats())) }) else {
        return SBX_PSK_REP_BAD_WORK;
    };
    if out.is_null() {
        return E_ARGS;
    }
    // SAFETY: as documented.
    unsafe {
        out.write(SbxPskRepStats {
            queued: s.queued,
            accepted: s.accepted,
            duplicates: s.duplicates,
            dropped_full: s.dropped_full,
            dropped_old: s.dropped_old,
            sent_records: s.sent_records,
            datagrams: s.datagrams,
        });
    }
    0
}

/// The locator of a position (millionths of a degree, north and east
/// positive), 4 or 6 characters, into `out` (7 bytes, NUL-terminated).
/// Only for an operator who picked "locator from GPS". 0, or -4, -10.
///
/// # Safety
/// `out` is NULL or points to 7 writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_grid_from_e6(
    lat_e6: i32,
    lon_e6: i32,
    chars: c_int,
    out: *mut c_char,
) -> c_int {
    if out.is_null() {
        return E_ARGS;
    }
    let Ok(chars) = u8::try_from(chars) else {
        return -4;
    };
    let Some(g) = grid::from_e6(lat_e6, lon_e6, chars) else {
        return -4;
    };
    // SAFETY: `out` points to 7 bytes.
    let dst = unsafe { core::slice::from_raw_parts_mut(out.cast::<u8>(), 7) };
    dst.fill(0);
    let b = g.as_str().as_bytes();
    if let Some(d) = dst.get_mut(..b.len()) {
        d.copy_from_slice(b);
    }
    0
}

#[cfg(test)]
mod tests {
    use super::*;

    const T0: u32 = 1_766_000_000;

    #[test]
    fn counts_out_of_range_are_refused_and_sizes_grow_with_them() {
        for (q, s) in [
            (0, 10),
            (10, 0),
            (-1, 10),
            (QUEUE as c_int + 1, 10),
            (10, SBX_PSK_REP_SEEN_MAX + 1),
        ] {
            assert_eq!(sbx_psk_rep_work_size(q, s), 0, "{q} {s}");
            let mut m = vec![0u8; 100_000];
            let r = unsafe { sbx_psk_rep_work_init(m.as_mut_ptr().cast(), 100_000, q, s, 1) };
            assert_eq!(r, E_ARGS);
        }
        assert!(sbx_psk_rep_work_size(24, 64) < sbx_psk_rep_work_size(25, 64));
        assert!(sbx_psk_rep_work_size(24, 64) < sbx_psk_rep_work_size(24, 65));
        // The firmware's choice is a fraction of the old static.
        assert!(
            sbx_psk_rep_work_size(32, 96) * 2 < (size_of::<pskreport::report::Reporter>() as u32)
        );
    }

    #[test]
    fn short_null_and_strange_memory_refused_without_a_panic() {
        let need = sbx_psk_rep_work_size(8, 16) as usize;
        let mut m = vec![0u8; need + 8];
        for off in 0..4 {
            let p = m[off..].as_mut_ptr().cast::<c_void>();
            assert_eq!(
                unsafe { sbx_psk_rep_work_init(p, need as u32 - 1, 8, 16, 1) },
                work::WORK_SMALL
            );
            // Never initialised: every call refuses it.
            assert_eq!(unsafe { sbx_psk_rep_enabled_in(p) }, 0);
            assert_eq!(unsafe { sbx_psk_rep_due_in_in(p, 0) }, -1);
            assert_eq!(
                unsafe {
                    sbx_psk_rep_set_station_in(
                        p,
                        c"N0CALL".as_ptr(),
                        c"FN42".as_ptr(),
                        core::ptr::null(),
                        c"S".as_ptr(),
                    )
                },
                SBX_PSK_REP_BAD_WORK
            );
            assert_eq!(
                unsafe {
                    sbx_psk_rep_add_in(
                        p,
                        0,
                        c"K1ABC".as_ptr(),
                        core::ptr::null(),
                        14_074_000,
                        0,
                        -10,
                        T0,
                    )
                },
                SBX_PSK_REP_BAD_WORK
            );
            let mut out = [0u8; 1400];
            assert_eq!(
                unsafe { sbx_psk_rep_poll_in(p, 0, T0, out.as_mut_ptr(), 1400) },
                SBX_PSK_REP_BAD_WORK
            );
            let mut st = SbxPskRepStats {
                queued: 9,
                accepted: 9,
                duplicates: 9,
                dropped_full: 9,
                dropped_old: 9,
                sent_records: 9,
                datagrams: 9,
            };
            assert_eq!(
                unsafe { sbx_psk_rep_stats_in(p, &mut st) },
                SBX_PSK_REP_BAD_WORK
            );
            assert_eq!(st.queued, 9);
            unsafe { sbx_psk_rep_enable_in(p, 1, 0) };
            assert_eq!(unsafe { sbx_psk_rep_enabled_in(p) }, 0);
            // The size asked, at any alignment, works; done refuses it again.
            assert_eq!(
                unsafe { sbx_psk_rep_work_init(p, need as u32, 8, 16, 1) },
                0
            );
            assert_eq!(
                unsafe {
                    sbx_psk_rep_set_station_in(
                        p,
                        c"N0CALL".as_ptr(),
                        c"FN42".as_ptr(),
                        core::ptr::null(),
                        c"S".as_ptr(),
                    )
                },
                0
            );
            unsafe { sbx_psk_rep_enable_in(p, 1, 0) };
            assert_eq!(unsafe { sbx_psk_rep_enabled_in(p) }, 1);
            for k in 0..8u32 {
                let call = std::ffi::CString::new(format!("K{k}ABC")).unwrap();
                assert_eq!(
                    unsafe {
                        sbx_psk_rep_add_in(
                            p,
                            0,
                            call.as_ptr(),
                            core::ptr::null(),
                            14_074_000,
                            0,
                            -10,
                            T0,
                        )
                    },
                    0
                );
            }
            assert_eq!(
                unsafe {
                    sbx_psk_rep_add_in(
                        p,
                        0,
                        c"K9ABC".as_ptr(),
                        core::ptr::null(),
                        14_074_000,
                        0,
                        -10,
                        T0,
                    )
                },
                -8
            );
            assert_eq!(unsafe { sbx_psk_rep_stats_in(p, &mut st) }, 0);
            assert_eq!((st.queued, st.dropped_full), (8, 1));
            unsafe { sbx_psk_rep_work_done(p) };
            assert_eq!(unsafe { sbx_psk_rep_enabled_in(p) }, 0);
        }
        assert_eq!(
            unsafe { sbx_psk_rep_work_init(core::ptr::null_mut(), 100_000, 8, 16, 1) },
            work::WORK_NULL
        );
        assert_eq!(unsafe { sbx_psk_rep_enabled_in(core::ptr::null_mut()) }, 0);
        unsafe { sbx_psk_rep_work_done(core::ptr::null_mut()) };
    }

    #[test]
    fn the_arrays_stay_inside_the_memory_given() {
        for (q, s) in [
            (1, 1),
            (7, 3),
            (32, 96),
            (QUEUE as c_int, SBX_PSK_REP_SEEN_MAX),
        ] {
            let need = sbx_psk_rep_work_size(q, s) as usize;
            let mut m = vec![0u8; need + 16];
            for off in 0..8 {
                // Guard bytes after the memory given stay untouched.
                m.fill(0xA5);
                let p = m[off..].as_mut_ptr().cast::<c_void>();
                assert_eq!(unsafe { sbx_psk_rep_work_init(p, need as u32, q, s, 5) }, 0);
                assert!(m[off + need..].iter().all(|&b| b == 0xA5), "{q} {s} {off}");
            }
        }
    }
}
