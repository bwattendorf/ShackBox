//! C interface for the WWV/WWVH 100 Hz time-code receiver (see
//! `include/shackbox_wwv.h`).
//!
//! AM audio from the receive path (8000, 12000, 16000, 24000 or 48000 Hz,
//! signed 16-bit mono) is pushed in; each decoded 60-second frame waits (one
//! at a time) to be taken with its UTC time, date, DST, leap-second and UT1
//! fields and a confidence figure, so the firmware can set or check the
//! clock with no GPS and no network. Receive only: nothing here transmits.
//! Integers and pointers only; one task. The state is a small static (see
//! the size report in `docs/cloud/time-signal.md`).

use core::cell::UnsafeCell;
use core::ffi::c_int;
use wwv::{Decode, Receiver};

/// A decoded frame (C: `struct sbx_wwv_time`). The time is UTC at the top of
/// the frame's minute.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxWwvTime {
    /// Full year, e.g. 2026 (the code carries two digits; 2000 is added).
    pub year: u16,
    /// Day of year, 1..=366.
    pub day_of_year: u16,
    /// Month 1..=12 and day 1..=31 worked out from the day of year.
    pub month: u8,
    pub day: u8,
    pub hour: u8,
    pub minute: u8,
    /// DST-change flag (second 2).
    pub dst1: u8,
    /// DST-in-effect flag (second 55).
    pub dst2: u8,
    /// 1 in the month a leap second will be inserted.
    pub leap_warning: u8,
    /// UT1 - UTC sign: 1 = positive.
    pub ut1_positive: u8,
    /// |UT1 - UTC| in tenths of a second, 0..=7.
    pub ut1_dsec: u8,
    /// 0..=100: how much of the frame's structure read as expected.
    pub confidence: u8,
    /// How many frames in a row made a consistent one-minute step ending
    /// here (1 for the first). Wait for 2 before trusting a clock set.
    pub agree: u16,
    /// Milliseconds from the top of this frame's minute to when it finished
    /// decoding (about 59000). A caller timestamps the take and subtracts
    /// this to recover the instant of the minute.
    pub since_ref_ms: u32,
    /// Counts the frames decoded since `sbx_wwv_rx_start`.
    pub seq: u32,
}

struct State {
    rx: Option<Receiver>,
    waiting: Option<Decode>,
    seq: u32,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(State {
    rx: None,
    waiting: None,
    seq: 0,
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// Start (or restart) the receiver for audio at `rate_hz` (8000, 12000,
/// 16000, 24000 or 48000; any multiple of 100 from 4000 to 48000).
/// Everything decoded so far is forgotten. Returns 0, or -1 for a rate it
/// does not take (the receiver is then stopped).
#[no_mangle]
pub extern "C" fn sbx_wwv_rx_start(rate_hz: c_int) -> c_int {
    let s = st();
    s.waiting = None;
    s.seq = 0;
    match u32::try_from(rate_hz).ok().and_then(Receiver::new) {
        Some(r) => {
            s.rx = Some(r);
            0
        }
        None => {
            s.rx = None;
            -1
        }
    }
}

/// Stop the receiver: every call does nothing until the next
/// `sbx_wwv_rx_start`.
#[no_mangle]
pub extern "C" fn sbx_wwv_rx_stop() {
    let s = st();
    s.rx = None;
    s.waiting = None;
}

/// Push AM audio.
///
/// # Safety
/// `x` points to `n` samples (or is null, which does nothing).
#[no_mangle]
pub unsafe extern "C" fn sbx_wwv_rx_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let State { rx, waiting, seq } = st();
    let Some(r) = rx.as_mut() else { return };
    // SAFETY: the caller promises n samples at x.
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    r.push(x, |d| {
        *seq = seq.wrapping_add(1);
        *waiting = Some(d);
    });
}

/// Receiver status bits: bit 0 the 100 Hz subcarrier is clearly present,
/// bit 1 the one-second clock is locked, bit 2 a frame top (the reference
/// hole) has been found. 0 before `sbx_wwv_rx_start`.
#[no_mangle]
pub extern "C" fn sbx_wwv_rx_state() -> c_int {
    match st().rx.as_ref() {
        None => 0,
        Some(r) => (r.signal() as c_int) | (r.locked() as c_int) << 1 | (r.synced() as c_int) << 2,
    }
}

/// Frames decoded since `sbx_wwv_rx_start`.
#[no_mangle]
pub extern "C" fn sbx_wwv_frames() -> c_int {
    st().rx
        .as_ref()
        .map_or(0, |r| r.frames().min(c_int::MAX as u32) as c_int)
}

/// Take the newest decoded frame, if one waits: into `out`. Returns 1, or 0
/// when none waits. Each decode is given once.
///
/// # Safety
/// `out` points to a `struct sbx_wwv_time`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wwv_take(out: *mut SbxWwvTime) -> c_int {
    if out.is_null() {
        return 0;
    }
    let s = st();
    let Some(d) = s.waiting.take() else {
        return 0;
    };
    let tc = &d.tc;
    let v = SbxWwvTime {
        year: tc.year,
        day_of_year: tc.day_of_year,
        month: tc.month,
        day: tc.day,
        hour: tc.hour,
        minute: tc.minute,
        dst1: tc.dst1 as u8,
        dst2: tc.dst2 as u8,
        leap_warning: tc.leap_warning as u8,
        ut1_positive: tc.ut1_positive as u8,
        ut1_dsec: tc.ut1_dsec,
        confidence: tc.confidence,
        agree: d.agree,
        since_ref_ms: d.since_ref_ms,
        seq: s.seq,
    };
    // SAFETY: out is a valid, writable struct pointer (checked non-null).
    unsafe { *out = v };
    1
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::f64::consts::PI;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    // Independent WWV frame + AM-audio encoder for the C-side chain, from
    // the NIST SP 432 second-by-second layout (not the crate's own field
    // constants).
    fn syms(
        yy: u16,
        doy: u16,
        hour: u16,
        min: u16,
        dst2: bool,
        ut1pos: bool,
        ut1: u16,
    ) -> [u8; 60] {
        let mut f = [1u8; 60]; // 1 = binary 0
        f[0] = 0; // hole
        for &m in &[9usize, 19, 29, 39, 49, 59] {
            f[m] = 3; // marker
        }
        let mut put = |pairs: &[(usize, u16)], mut v: u16| {
            let mut p = pairs.to_vec();
            p.sort_by_key(|&(_, w)| core::cmp::Reverse(w));
            for (sec, w) in p {
                if v >= w {
                    f[sec] = 2; // binary 1
                    v -= w;
                }
            }
        };
        put(&[(4, 1), (5, 2), (6, 4), (7, 8)], yy % 10);
        put(&[(51, 10), (52, 20), (53, 40), (54, 80)], (yy / 10) * 10);
        put(&[(10, 1), (11, 2), (12, 4), (13, 8)], min % 10);
        put(&[(15, 10), (16, 20), (17, 40)], (min / 10) * 10);
        put(&[(20, 1), (21, 2), (22, 4), (23, 8)], hour % 10);
        put(&[(25, 10), (26, 20)], (hour / 10) * 10);
        put(&[(30, 1), (31, 2), (32, 4), (33, 8)], doy % 10);
        put(
            &[(35, 10), (36, 20), (37, 40), (38, 80)],
            (doy / 10 % 10) * 10,
        );
        put(&[(40, 100), (41, 200)], (doy / 100) * 100);
        put(&[(56, 1), (57, 2), (58, 4)], ut1);
        if dst2 {
            f[55] = 2;
        }
        if ut1pos {
            f[50] = 2;
        }
        f
    }

    fn minute_audio(s: &[u8; 60], rate: u32, amp: f64, sd: f64, seed: &mut u64) -> Vec<i16> {
        let r = rate as f64;
        let mut out = Vec::new();
        let mut ph = 0.0f64;
        let g = |seed: &mut u64| {
            let mut v = 0.0;
            for _ in 0..12 {
                *seed = seed.wrapping_mul(6364136223846793005).wrapping_add(1);
                v += ((*seed >> 40) & 0xFFFFFF) as f64 / 16_777_216.0;
            }
            v - 6.0
        };
        for &sym in s {
            let ms = match sym {
                1 => 170.0,
                2 => 470.0,
                3 => 770.0,
                _ => 0.0,
            };
            let on0 = (0.03 * r) as usize;
            let on1 = on0 + ((ms / 1000.0) * r) as usize;
            for n in 0..rate as usize {
                let mut v = sd * g(seed);
                ph += 2.0 * PI * 100.0 / r;
                if n >= on0 && n < on1 {
                    v += amp * ph.sin();
                }
                out.push(v.clamp(-32768.0, 32767.0) as i16);
            }
        }
        out
    }

    #[test]
    fn a_clean_signal_decodes_through_the_c_interface() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_wwv_rx_start(11_025), -1); // not a multiple of 100
        assert_eq!(sbx_wwv_rx_start(12_000), 0);
        let mut seed = 42u64;
        let mut got = None;
        for m in 0..3u16 {
            let s = syms(26, 359, 20, 8 + m, true, true, 2);
            let a = minute_audio(&s, 12_000, 4000.0, 300.0, &mut seed);
            for c in a.chunks(240) {
                unsafe { sbx_wwv_rx_push(c.as_ptr(), c.len() as c_int) };
                let mut t = SbxWwvTime::default();
                if unsafe { sbx_wwv_take(&mut t) } == 1 {
                    got = Some(t);
                }
            }
        }
        let t = got.expect("a clean signal decodes");
        assert_eq!((t.year, t.day_of_year, t.hour), (2026, 359, 20));
        assert!((8..=10).contains(&t.minute));
        assert_eq!((t.month, t.day), (12, 25));
        assert_eq!((t.dst2, t.ut1_positive, t.ut1_dsec), (1, 1, 2));
        assert!(t.confidence >= 90);
        assert!(t.seq >= 1);
        // Taken once.
        let mut t2 = SbxWwvTime::default();
        assert_eq!(unsafe { sbx_wwv_take(&mut t2) }, 0);
        sbx_wwv_rx_stop();
    }

    #[test]
    fn noise_alone_gives_nothing_and_null_is_safe() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_wwv_rx_start(12_000), 0);
        let mut seed = 9u64;
        let mut decodes = 0;
        for _ in 0..3 {
            let s = [0u8; 60];
            let a = minute_audio(&s, 12_000, 0.0, 400.0, &mut seed);
            for c in a.chunks(240) {
                unsafe { sbx_wwv_rx_push(c.as_ptr(), c.len() as c_int) };
                let mut t = SbxWwvTime::default();
                decodes += unsafe { sbx_wwv_take(&mut t) };
            }
        }
        assert_eq!(decodes, 0);
        unsafe {
            sbx_wwv_rx_push(core::ptr::null(), 10);
            assert_eq!(sbx_wwv_take(core::ptr::null_mut()), 0);
        }
        sbx_wwv_rx_stop();
    }

    #[test]
    fn calls_before_start_do_nothing() {
        let _g = LOCK.lock().unwrap();
        sbx_wwv_rx_stop();
        assert_eq!(sbx_wwv_rx_state(), 0);
        assert_eq!(sbx_wwv_frames(), 0);
        let mut t = SbxWwvTime::default();
        assert_eq!(unsafe { sbx_wwv_take(&mut t) }, 0);
        let buf = [0i16; 16];
        unsafe { sbx_wwv_rx_push(buf.as_ptr(), 16) };
    }
}
