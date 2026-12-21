//! C interface for the antenna SWR sweep (see `include/shackbox_antenna.h`).
//!
//! Only the logic: it tells the radio code what to do (set a frequency and
//! transmit, or stop) and takes the SWR meter's reading. Setting the power
//! low, keying the transmitter and reading the meter are the radio code's
//! job. Nothing is allowed until the operator adds frequency ranges.
//! Integers and pointers only; one task, never an interrupt.

use antenna::analysis::summarize;
use antenna::sweep::{Cmd, Error, Plan, Range, State, Sweep, MAX_POINTS, MAX_RANGES};
use core::cell::UnsafeCell;
use core::ffi::c_int;

struct Inner {
    allowed: [Range; MAX_RANGES],
    n_allowed: usize,
    plan: Option<Plan>,
    sweep: Sweep,
    /// The frequency the last `Cmd::Key` asked for.
    key_hz: u32,
    trip_x10: u16,
}

struct Global(UnsafeCell<Inner>);
// One task only (module comment).
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(Inner {
    allowed: [Range {
        low_hz: 0,
        high_hz: 0,
    }; MAX_RANGES],
    n_allowed: 0,
    plan: None,
    sweep: Sweep::new(),
    key_hz: 0,
    trip_x10: antenna::sweep::DEFAULT_TRIP_X10,
}));

fn st() -> &'static mut Inner {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Forget the allowed ranges: nothing can be swept until some are added.
#[no_mangle]
pub extern "C" fn sbx_ant_allow_clear() {
    st().n_allowed = 0;
}

/// Allow sweeping `low_hz`..`high_hz` (a band you may transmit in). 0, or
/// -1 if the list is full or the range is backwards.
#[no_mangle]
pub extern "C" fn sbx_ant_allow_add(low_hz: u32, high_hz: u32) -> c_int {
    let s = st();
    if s.n_allowed == MAX_RANGES || low_hz > high_hz {
        return -1;
    }
    s.allowed[s.n_allowed] = Range { low_hz, high_hz };
    s.n_allowed += 1;
    0
}

/// SWR (tenths) at or above which three readings in a row stop the sweep
/// (default 100 = 10:1). 10..=1000.
#[no_mangle]
pub extern "C" fn sbx_ant_set_trip(swr_x10: c_int) {
    st().trip_x10 = swr_x10.clamp(10, 1000) as u16;
}

/// Plan a sweep. 0, or -1 bad shape (start not below stop, points not 2 to
/// 101), -2 not inside an allowed range, -3 more than 10 s of carrier in
/// all (points times settle time).
#[no_mangle]
pub extern "C" fn sbx_ant_plan(
    start_hz: u32,
    stop_hz: u32,
    points: c_int,
    settle_ms: c_int,
) -> c_int {
    let s = st();
    let (Ok(points), Ok(settle)) = (u16::try_from(points), u16::try_from(settle_ms)) else {
        return -1;
    };
    match Plan::new(start_hz, stop_hz, points, settle, &s.allowed[..s.n_allowed]) {
        Ok(mut p) => {
            p.trip_x10 = s.trip_x10;
            s.plan = Some(p);
            0
        }
        Err(Error::BadShape) => -1,
        Err(Error::OutsideAllowed) => -2,
        Err(Error::TooLong) => -3,
    }
}

/// Begin the planned sweep. 0, or -1 if there is no plan or one is running.
#[no_mangle]
pub extern "C" fn sbx_ant_start() -> c_int {
    let s = st();
    match s.plan {
        Some(p) if s.sweep.state() != State::Running => {
            s.sweep.start(p);
            0
        }
        _ => -1,
    }
}

/// Stop now; the next tick says unkey (2).
#[no_mangle]
pub extern "C" fn sbx_ant_abort() {
    st().sweep.abort();
}

/// Advance `dt_ms` with the latest SWR meter reading (tenths). Returns what
/// to do: 0 nothing; 1 set the frequency `sbx_ant_freq_hz()` and transmit
/// (stay keyed if already); 2 stop transmitting. Call every few ms while
/// `sbx_ant_state()` is 1, and once more after it changes to get the stop.
#[no_mangle]
pub extern "C" fn sbx_ant_tick(dt_ms: c_int, swr_x10: c_int) -> c_int {
    let s = st();
    let swr = swr_x10.clamp(0, 999) as u16;
    match s.sweep.tick(dt_ms.max(0) as u32, swr) {
        Cmd::Idle => 0,
        Cmd::Key(hz) => {
            s.key_hz = hz;
            1
        }
        Cmd::Unkey => 2,
    }
}

/// The frequency a tick result of 1 asked for.
#[no_mangle]
pub extern "C" fn sbx_ant_freq_hz() -> u32 {
    st().key_hz
}

/// 0 idle, 1 running, 2 done, 3 aborted, 4 stopped by the trip level (no
/// antenna, or a short).
#[no_mangle]
pub extern "C" fn sbx_ant_state() -> c_int {
    match st().sweep.state() {
        State::Idle => 0,
        State::Running => 1,
        State::Done => 2,
        State::Aborted => 3,
        State::Tripped => 4,
    }
}

/// Readings taken so far.
#[no_mangle]
pub extern "C" fn sbx_ant_count() -> c_int {
    st().sweep.readings().len() as c_int
}

/// SWR (tenths) at point `i`, or -1 if not taken.
#[no_mangle]
pub extern "C" fn sbx_ant_reading(i: c_int) -> c_int {
    st().sweep
        .readings()
        .get(usize::try_from(i).unwrap_or(usize::MAX))
        .map_or(-1, |&r| r as c_int)
}

/// Frequency of point `i`, Hz; 0 if there is no plan or `i` is out of range.
#[no_mangle]
pub extern "C" fn sbx_ant_point_hz(i: c_int) -> u32 {
    match (st().plan, usize::try_from(i)) {
        (Some(p), Ok(i)) if i < p.points as usize => p.freq_hz(i),
        _ => 0,
    }
}

/// What the readings so far say.
#[repr(C)]
pub struct SbxAntSummary {
    pub min_index: i32,
    pub min_hz: u32,
    /// Tenths.
    pub min_swr_x10: i32,
    /// Hz under 2.0:1 around the minimum; 0 if the minimum is above 2.0.
    pub bw_2_hz: u32,
    /// Hz under 1.5:1.
    pub bw_15_hz: u32,
    /// 1 if the stretch runs off an end of the sweep (so is really wider).
    pub bw_2_clipped: u8,
    pub bw_15_clipped: u8,
}

/// Summarise the readings so far. 0, or -1 if there are none.
///
/// # Safety
/// `out` points to an `SbxAntSummary`.
#[no_mangle]
pub unsafe extern "C" fn sbx_ant_summary(out: *mut SbxAntSummary) -> c_int {
    let s = st();
    let (Some(plan), false) = (s.plan, out.is_null()) else {
        return -1;
    };
    let Some(sum) = summarize(&plan, s.sweep.readings()) else {
        return -1;
    };
    unsafe {
        out.write(SbxAntSummary {
            min_index: sum.min_index as i32,
            min_hz: sum.min_hz,
            min_swr_x10: sum.min_swr_x10 as i32,
            bw_2_hz: sum.bw_2_hz,
            bw_15_hz: sum.bw_15_hz,
            bw_2_clipped: sum.bw_2_clipped as u8,
            bw_15_clipped: sum.bw_15_clipped as u8,
        });
    }
    0
}

/// Most points in a sweep (for sizing arrays).
#[no_mangle]
pub extern "C" fn sbx_ant_max_points() -> c_int {
    MAX_POINTS as c_int
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    /// Run a planned sweep against a meter like a 2 m antenna at 145 MHz.
    fn run(meter: impl Fn(u32) -> c_int) -> (Vec<c_int>, u32) {
        assert_eq!(sbx_ant_start(), 0);
        let (mut cmds, mut f) = (Vec::new(), 0u32);
        for _ in 0..20_000 {
            let c = sbx_ant_tick(5, meter(f));
            if c == 1 {
                f = sbx_ant_freq_hz();
            }
            if c != 0 {
                cmds.push(c);
            }
            if c == 2 {
                break;
            }
        }
        (cmds, f)
    }

    #[test]
    fn nothing_is_allowed_until_ranges_are_added() {
        let _g = LOCK.lock().unwrap();
        sbx_ant_allow_clear();
        assert_eq!(sbx_ant_plan(144_000_000, 146_000_000, 21, 30), -2);
        assert_eq!(sbx_ant_allow_add(5, 1), -1);
        assert_eq!(sbx_ant_allow_add(144_000_000, 148_000_000), 0);
        assert_eq!(sbx_ant_plan(144_000_000, 146_000_000, 21, 30), 0);
        assert_eq!(sbx_ant_plan(100_000_000, 101_000_000, 21, 30), -2);
        assert_eq!(sbx_ant_plan(146_000_000, 144_000_000, 21, 30), -1);
        assert_eq!(sbx_ant_plan(144_000_000, 146_000_000, 101, 200), -3);
        assert_eq!(sbx_ant_plan(144_000_000, 146_000_000, -4, 30), -1);
    }

    #[test]
    fn a_sweep_and_its_summary_through_the_c_interface() {
        let _g = LOCK.lock().unwrap();
        sbx_ant_allow_clear();
        sbx_ant_allow_add(144_000_000, 148_000_000);
        sbx_ant_set_trip(100);
        assert_eq!(sbx_ant_plan(144_000_000, 146_000_000, 41, 30), 0);
        let (cmds, _) = run(|f| 10 + (f.abs_diff(145_000_000) / 25_000) as c_int);
        assert_eq!(sbx_ant_state(), 2);
        assert_eq!(cmds.iter().filter(|&&c| c == 1).count(), 41);
        assert_eq!(cmds.last(), Some(&2));
        assert_eq!(sbx_ant_count(), 41);
        assert_eq!(sbx_ant_reading(41), -1);
        assert_eq!(sbx_ant_point_hz(0), 144_000_000);
        assert_eq!(sbx_ant_point_hz(40), 146_000_000);
        let mut sum = std::mem::MaybeUninit::<SbxAntSummary>::uninit();
        assert_eq!(unsafe { sbx_ant_summary(sum.as_mut_ptr()) }, 0);
        let sum = unsafe { sum.assume_init() };
        assert!(sum.min_hz.abs_diff(145_000_000) <= 50_000);
        assert!(sum.bw_2_hz > sum.bw_15_hz && sum.bw_15_hz > 0);
        // A finished sweep can be run again; while one runs, start is refused,
        // and an abort asks for the transmitter to stop.
        assert_eq!(sbx_ant_start(), 0);
        assert_eq!(sbx_ant_start(), -1);
        sbx_ant_abort();
        assert_eq!(sbx_ant_state(), 3);
        assert_eq!(sbx_ant_tick(5, 10), 2);
        assert_eq!(sbx_ant_tick(5, 10), 0);
    }

    #[test]
    fn no_antenna_stops_the_sweep_and_asks_to_unkey() {
        let _g = LOCK.lock().unwrap();
        sbx_ant_allow_clear();
        sbx_ant_allow_add(144_000_000, 148_000_000);
        assert_eq!(sbx_ant_plan(144_000_000, 148_000_000, 81, 30), 0);
        let (cmds, _) = run(|_| 999);
        assert_eq!(sbx_ant_state(), 4);
        assert_eq!(cmds.last(), Some(&2));
        assert!(sbx_ant_count() < 10);
    }
}
