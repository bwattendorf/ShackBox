//! C interface for the satellite uplink/downlink planner (see
//! `include/shackbox_satup.h`).
//!
//! Pick a bird from the table (or give an FM or linear transponder by
//! hand), then ask, for a satellite loaded through `sbx_sat_*` and the
//! station set there, which frequencies to send and receive on at a given
//! moment, or every so often through a pass. **Frequencies only**: nothing
//! here keys, asks for transmit or touches PTT; the firmware's transmit
//! check decides whether anything is ever sent on them.
//!
//! Integers and pointers only (no float or double by value): Hz as
//! `uint32_t`, tones in tenths of a hertz, times Unix milliseconds, range
//! rate in mm/s, angles centidegrees. One task only.

use crate::sat_if::{cdeg_i, cdeg_u, model, model_err, observer};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use sat::birds::{Bird, Kind, Status, BIRDS, TABLE_DATE};
use sat::look::C_KM_S;
use sat::time::unix_ms_to_days;
use sat::uplink::{Freqs, Leg, PlanError, Planner};

pub const E_INDEX: c_int = -1;
pub const E_NO_OBSERVER: c_int = -2;
pub const E_ARG: c_int = -3;
pub const E_OUTSIDE_UP: c_int = -20;
pub const E_OUTSIDE_DOWN: c_int = -21;
pub const E_PASSBAND: c_int = -22;
pub const E_BAD_PASSBAND: c_int = -23;
pub const E_TONE: c_int = -24;
pub const E_STEP: c_int = -25;
pub const E_NO_PLAN: c_int = -26;
pub const E_RANGE_RATE: c_int = -27;

/// Name buffer in `struct sbx_satup_bird` (with its terminating zero).
pub const NAME_BUF: usize = 12;

fn plan_err(e: PlanError) -> c_int {
    match e {
        PlanError::OutsideSatBand(Leg::Up) => E_OUTSIDE_UP,
        PlanError::OutsideSatBand(Leg::Down) => E_OUTSIDE_DOWN,
        PlanError::OutsidePassband => E_PASSBAND,
        PlanError::BadPassband => E_BAD_PASSBAND,
        PlanError::BadTone => E_TONE,
        PlanError::BadStep => E_STEP,
        PlanError::BadRangeRate => E_RANGE_RATE,
        PlanError::Orbit(e) => model_err(e),
    }
}

struct Global(UnsafeCell<Option<Planner>>);
// One task only (see the module comment).
unsafe impl Sync for Global {}
static P: Global = Global(UnsafeCell::new(None));

fn planner() -> &'static mut Option<Planner> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *P.0.get() }
}

/// Same layout as `struct sbx_satup_bird`.
#[repr(C)]
#[derive(Clone, Copy, Default, Debug)]
pub struct CBird {
    pub name: [c_char; NAME_BUF],
    pub norad: u32,
    pub up_lo_hz: u32,
    pub up_hi_hz: u32,
    pub dn_lo_hz: u32,
    pub dn_hi_hz: u32,
    pub ctcss_dhz: u16,
    pub arm_ctcss_dhz: u16,
    /// 0 FM, 1 linear, 2 linear inverting.
    pub kind: u8,
    /// 0 active, 1 part time, 2 unreliable, 3 inactive.
    pub status: u8,
    /// 1 if the IC-705 can transmit the uplink and receive the downlink.
    pub ic705_ok: u8,
    /// 1 if the planner accepts it (all inside the amateur-satellite bands).
    pub plannable: u8,
}

/// Same layout as `struct sbx_satup_freqs`.
#[repr(C)]
#[derive(Clone, Copy, Default, Debug)]
pub struct CFreqs {
    pub unix_ms: i64,
    pub up_hz: u32,
    pub dn_hz: u32,
    pub range_rate_mm_s: i32,
    /// What the satellite hears minus the target, millihertz (rounding).
    pub up_err_mhz: i32,
    /// Downlink point tuned minus the target, millihertz (rounding).
    pub dn_err_mhz: i32,
    pub az_cdeg: u16,
    pub el_cdeg: i16,
    pub ctcss_dhz: u16,
    pub pad: u16,
    pub pad2: u32,
}

fn u32_hz(hz: u64) -> u32 {
    u32::try_from(hz).unwrap_or(u32::MAX)
}

fn c_bird(b: &Bird) -> CBird {
    let mut name = [0 as c_char; NAME_BUF];
    for (d, s) in name.iter_mut().zip(b.name.bytes().take(NAME_BUF - 1)) {
        *d = s as c_char;
    }
    CBird {
        name,
        norad: b.norad,
        up_lo_hz: u32_hz(b.up_lo_hz),
        up_hi_hz: u32_hz(b.up_hi_hz),
        dn_lo_hz: u32_hz(b.dn_lo_hz),
        dn_hi_hz: u32_hz(b.dn_hi_hz),
        ctcss_dhz: b.ctcss_dhz,
        arm_ctcss_dhz: b.arm_ctcss_dhz,
        kind: match b.kind {
            Kind::Fm => 0,
            Kind::Linear { inverting: false } => 1,
            Kind::Linear { inverting: true } => 2,
        },
        status: match b.status {
            Status::Active => 0,
            Status::Part => 1,
            Status::Unreliable => 2,
            Status::Inactive => 3,
        },
        ic705_ok: u8::from(b.ic705_ok()),
        plannable: u8::from(b.planner(1).is_ok()),
    }
}

fn mhz(x: f64) -> i32 {
    libm::round(x * 1000.0).clamp(f64::from(i32::MIN), f64::from(i32::MAX)) as i32
}

fn c_freqs(f: &Freqs, p: &Planner) -> CFreqs {
    let (up_sat, dn_sat) = p.sat_frame();
    CFreqs {
        unix_ms: f.unix_ms,
        up_hz: u32_hz(f.up_hz),
        dn_hz: u32_hz(f.dn_hz),
        range_rate_mm_s: libm::round(f.range_rate_km_s * 1e6) as i32,
        up_err_mhz: mhz(f.up_sat_hz - up_sat),
        dn_err_mhz: mhz(f.dn_sat_hz - dn_sat),
        az_cdeg: cdeg_u(f.az_deg),
        el_cdeg: cdeg_i(f.el_deg),
        ctcss_dhz: f.ctcss_dhz,
        pad: 0,
        pad2: 0,
    }
}

/// When the bird table was read from its sources, as YYYYMMDD.
#[no_mangle]
pub extern "C" fn sbx_satup_table_date() -> i32 {
    i32::from(TABLE_DATE.0) * 10_000 + i32::from(TABLE_DATE.1) * 100 + i32::from(TABLE_DATE.2)
}

/// How many birds the table holds.
#[no_mangle]
pub extern "C" fn sbx_satup_bird_count() -> c_int {
    BIRDS.len() as c_int
}

/// Bird `i` of the table. 0 or `E_INDEX` / `E_ARG`.
///
/// # Safety
/// `out` is writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_satup_bird(i: u32, out: *mut CBird) -> c_int {
    if out.is_null() {
        return E_ARG;
    }
    match BIRDS.get(i as usize) {
        Some(b) => {
            unsafe { *out = c_bird(b) };
            0
        }
        None => E_INDEX,
    }
}

/// The first table entry with this catalog number, or `E_INDEX`.
#[no_mangle]
pub extern "C" fn sbx_satup_bird_find(norad: u32) -> c_int {
    BIRDS
        .iter()
        .position(|b| b.norad == norad)
        .map_or(E_INDEX, |i| i as c_int)
}

fn set(r: Result<Planner, PlanError>) -> c_int {
    match r {
        Ok(p) => {
            *planner() = Some(p);
            0
        }
        Err(e) => plan_err(e),
    }
}

/// Plan for table bird `i`, frequencies rounded to `step_hz` (0 or 1:
/// 1 Hz; at most 100 kHz). A linear bird starts at the middle of its
/// downlink passband. On a refusal the previous plan is kept.
#[no_mangle]
pub extern "C" fn sbx_satup_use_bird(i: u32, step_hz: u32) -> c_int {
    match BIRDS.get(i as usize) {
        Some(b) => set(b.planner(step_hz)),
        None => E_INDEX,
    }
}

/// Plan for an FM bird given by hand. `ctcss_dhz` 0 for no tone.
#[no_mangle]
pub extern "C" fn sbx_satup_use_fm(up_hz: u32, dn_hz: u32, ctcss_dhz: u16, step_hz: u32) -> c_int {
    set(Planner::fm(
        u64::from(up_hz),
        u64::from(dn_hz),
        ctcss_dhz,
        step_hz,
    ))
}

/// Plan for a linear transponder given by hand, worked at `point_hz` in
/// the downlink passband (satellite frame). `inverting` 0 or 1.
#[no_mangle]
pub extern "C" fn sbx_satup_use_linear(
    up_lo_hz: u32,
    up_hi_hz: u32,
    dn_lo_hz: u32,
    dn_hi_hz: u32,
    inverting: u8,
    point_hz: u32,
    step_hz: u32,
) -> c_int {
    if inverting > 1 {
        return E_ARG;
    }
    set(Planner::linear(
        u64::from(up_lo_hz),
        u64::from(up_hi_hz),
        u64::from(dn_lo_hz),
        u64::from(dn_hi_hz),
        inverting == 1,
        u64::from(point_hz),
        step_hz,
    ))
}

/// Move a linear plan's "one true frequency" to `point_hz` (downlink,
/// satellite frame). `E_PASSBAND` outside it or for an FM plan.
#[no_mangle]
pub extern "C" fn sbx_satup_set_point(point_hz: u32) -> c_int {
    match planner().as_mut() {
        Some(p) => p
            .set_point(u64::from(point_hz))
            .map_or_else(plan_err, |()| 0),
        None => E_NO_PLAN,
    }
}

/// The satellite-frame downlink a receiver tuned to `heard_hz` is on, at
/// range rate `range_rate_mm_s` (to move the point to where the operator
/// tuned by ear).
///
/// # Safety
/// `point_hz` is writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_satup_point_from_heard(
    heard_hz: u32,
    range_rate_mm_s: i32,
    point_hz: *mut u32,
) -> c_int {
    if point_hz.is_null() {
        return E_ARG;
    }
    match Planner::point_from_heard(u64::from(heard_hz), f64::from(range_rate_mm_s) / 1e6) {
        Some(f) => {
            unsafe { *point_hz = u32_hz(f) };
            0
        }
        None => E_RANGE_RATE,
    }
}

/// The plan's CTCSS tone, tenths of a hertz (0: none), or `E_NO_PLAN`.
#[no_mangle]
pub extern "C" fn sbx_satup_ctcss_dhz() -> c_int {
    planner()
        .as_ref()
        .map_or(E_NO_PLAN, |p| c_int::from(p.ctcss_dhz()))
}

/// The frequencies for satellite `sat_idx` (from `sbx_sat_*`) at
/// `unix_ms`. 0 or a negative error.
///
/// # Safety
/// `out` is writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_satup_at(sat_idx: u32, unix_ms: i64, out: *mut CFreqs) -> c_int {
    if out.is_null() {
        return E_ARG;
    }
    let Some(p) = planner().as_ref() else {
        return E_NO_PLAN;
    };
    let r = (|| {
        let m = model(sat_idx)?;
        let o = observer()?;
        p.at(m, o, unix_ms_to_days(unix_ms)).map_err(plan_err)
    })();
    match r {
        Ok(f) => {
            unsafe { *out = c_freqs(&f, p) };
            0
        }
        Err(e) => e,
    }
}

/// The frequencies every `step_ms` (at least 100) from `from_ms` to
/// `to_ms` (the last at `to_ms`), at most `cap`. Returns how many, or a
/// negative error if the first point is refused; a later refusal ends the
/// list there.
///
/// # Safety
/// `out` has room for `cap` entries.
#[no_mangle]
pub unsafe extern "C" fn sbx_satup_plan(
    sat_idx: u32,
    from_ms: i64,
    to_ms: i64,
    step_ms: u32,
    out: *mut CFreqs,
    cap: u32,
) -> c_int {
    if out.is_null() || step_ms < 100 || to_ms < from_ms {
        return E_ARG;
    }
    let Some(p) = planner().as_ref() else {
        return E_NO_PLAN;
    };
    let m = match model(sat_idx) {
        Ok(m) => m,
        Err(e) => return e,
    };
    let o = match observer() {
        Ok(o) => o,
        Err(e) => return e,
    };
    let dst = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    let mut n = 0usize;
    let mut t_ms = from_ms;
    for d in dst.iter_mut() {
        let last = t_ms >= to_ms;
        if last {
            t_ms = to_ms;
        }
        match p.at(m, o, unix_ms_to_days(t_ms)) {
            Ok(f) => *d = c_freqs(&f, p),
            Err(e) if n == 0 => return plan_err(e),
            Err(_) => break,
        }
        n += 1;
        if last {
            break;
        }
        t_ms = t_ms.saturating_add(i64::from(step_ms));
    }
    n as c_int
}

/// The speed of light the planner uses, in m/s (for a caller's own
/// display arithmetic).
#[no_mangle]
pub extern "C" fn sbx_satup_c_m_s() -> u32 {
    (C_KM_S * 1000.0) as u32
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::sat_if::{sbx_sat_load, sbx_sat_passes, sbx_sat_set_observer, CPass};

    // SO-50, epoch 2026-12-20 (SatNOGS DB / Space-Track, docs/PROVENANCE.md).
    const SO50: &str = "SO-50\n1 27607U 02058C   26354.51621341  .00000247  00000-0  47366-4 0  9993\n2 27607  64.5526 272.3372 0064804 227.7553 131.8046 14.83408644292098\n";

    #[test]
    fn layout_matches_the_header() {
        assert_eq!(core::mem::size_of::<CBird>(), 40);
        assert_eq!(core::mem::size_of::<CFreqs>(), 40);
    }

    #[test]
    fn whole_flow() {
        let _g = crate::SHARED.lock();
        assert_eq!(sbx_satup_table_date(), 20_261_220);
        let n = sbx_satup_bird_count();
        assert!(n > 20);
        let i = sbx_satup_bird_find(27_607);
        assert!(i >= 0);
        let mut b = CBird::default();
        assert_eq!(unsafe { sbx_satup_bird(i as u32, &mut b) }, 0);
        let name: Vec<u8> = b
            .name
            .iter()
            .take_while(|&&c| c != 0)
            .map(|&c| c as u8)
            .collect();
        assert_eq!(name, b"SO-50");
        assert_eq!(
            (
                b.kind,
                b.ctcss_dhz,
                b.arm_ctcss_dhz,
                b.ic705_ok,
                b.plannable
            ),
            (0, 670, 744, 1, 1)
        );
        assert_eq!(unsafe { sbx_satup_bird(n as u32, &mut b) }, E_INDEX);
        let ao7b = (0..n as u32).find(|&k| {
            let mut x = CBird::default();
            unsafe { sbx_satup_bird(k, &mut x) };
            x.name.starts_with(&[
                b'A' as c_char,
                b'O' as c_char,
                b'-' as c_char,
                b'7' as c_char,
                b' ' as c_char,
                b'B' as c_char,
            ])
        });
        let ao7b = ao7b.unwrap();
        unsafe { sbx_satup_bird(ao7b, &mut b) };
        assert_eq!((b.kind, b.plannable), (2, 0));

        // No plan yet (other tests share the global: clear it).
        *planner() = None;
        let mut f = CFreqs::default();
        assert_eq!(unsafe { sbx_satup_at(0, 0, &mut f) }, E_NO_PLAN);
        assert_eq!(sbx_satup_use_bird(ao7b, 1), E_OUTSIDE_UP);
        assert_eq!(sbx_satup_use_bird(i as u32, 1), 0);
        assert_eq!(sbx_satup_ctcss_dhz(), 670);
        assert_eq!(sbx_satup_set_point(436_795_000), E_PASSBAND);

        assert_eq!(
            unsafe { sbx_sat_load(SO50.as_ptr().cast(), SO50.len() as u32) },
            1
        );
        assert_eq!(sbx_sat_set_observer(42_360_000, -71_060_000, 20), 0);
        // 2026-12-21 00:00 UTC, one day.
        let t0 = 1_797_811_200_000i64;
        let mut ps = [CPass::default(); 8];
        let k = unsafe {
            sbx_sat_passes(
                0,
                t0,
                86_400,
                2000,
                ps.as_mut_ptr(),
                8,
                core::ptr::null_mut(),
            )
        };
        assert!(k >= 1, "{k}");
        let p = ps[0];
        let mut pts = [CFreqs::default(); 200];
        let m = unsafe { sbx_satup_plan(0, p.aos_ms, p.los_ms, 5000, pts.as_mut_ptr(), 200) };
        let expect = ((p.los_ms - p.aos_ms) as f64 / 5000.0).ceil() as c_int + 1;
        assert!((m - expect).abs() <= 1, "{m} {expect}");
        let first = pts[0];
        let last = pts[m as usize - 1];
        assert_eq!(first.unix_ms, p.aos_ms);
        assert_eq!(last.unix_ms, p.los_ms);
        // Approaching at AOS: heard high, sent low; the other way at LOS.
        assert!(first.range_rate_mm_s < 0 && last.range_rate_mm_s > 0);
        assert!(first.dn_hz > 436_795_000 && first.up_hz < 145_850_000);
        assert!(last.dn_hz < 436_795_000 && last.up_hz > 145_850_000);
        for q in &pts[..m as usize] {
            assert!(
                q.up_err_mhz.abs() <= 500 && q.dn_err_mhz.abs() <= 501,
                "{q:?}"
            );
            assert_eq!(q.ctcss_dhz, 670);
        }
        // The same numbers as the library.
        let lib = by_lib(p.tca_ms);
        assert_eq!(unsafe { sbx_satup_at(0, p.tca_ms, &mut f) }, 0);
        assert_eq!((f.up_hz, f.dn_hz), lib);

        // Linear by hand (RS-44's passbands), point moved, then by ear.
        assert_eq!(
            sbx_satup_use_linear(
                145_935_000,
                145_995_000,
                435_610_000,
                435_670_000,
                1,
                435_640_000,
                10
            ),
            0
        );
        assert_eq!(sbx_satup_ctcss_dhz(), 0);
        assert_eq!(sbx_satup_set_point(435_600_000), E_PASSBAND);
        assert_eq!(sbx_satup_set_point(435_620_000), 0);
        assert_eq!(unsafe { sbx_satup_at(0, p.aos_ms, &mut f) }, 0);
        assert_eq!(f.dn_hz % 10, 0);
        let mut pt = 0u32;
        assert_eq!(
            unsafe { sbx_satup_point_from_heard(f.dn_hz, f.range_rate_mm_s, &mut pt) },
            0
        );
        assert!(pt.abs_diff(435_620_000) <= 6, "{pt}");
        assert_eq!(
            unsafe { sbx_satup_point_from_heard(f.dn_hz, 25_000_000, &mut pt) },
            E_RANGE_RATE
        );

        // Refusals.
        assert_eq!(
            sbx_satup_use_fm(146_520_000, 436_795_000, 0, 1),
            E_OUTSIDE_UP
        );
        assert_eq!(
            sbx_satup_use_fm(145_850_000, 446_000_000, 0, 1),
            E_OUTSIDE_DOWN
        );
        assert_eq!(sbx_satup_use_fm(145_850_000, 436_795_000, 671, 1), E_TONE);
        assert_eq!(
            sbx_satup_use_fm(145_850_000, 436_795_000, 0, 200_000),
            E_STEP
        );
        assert_eq!(
            sbx_satup_use_linear(
                145_935_000,
                145_995_000,
                435_610_000,
                435_660_000,
                1,
                435_640_000,
                1
            ),
            E_BAD_PASSBAND
        );
        assert_eq!(
            sbx_satup_use_linear(
                145_935_000,
                145_995_000,
                435_610_000,
                435_670_000,
                2,
                435_640_000,
                1
            ),
            E_ARG
        );
        unsafe {
            assert_eq!(
                sbx_satup_plan(0, p.aos_ms, p.los_ms, 99, pts.as_mut_ptr(), 10),
                E_ARG
            );
            assert_eq!(
                sbx_satup_plan(0, p.los_ms, p.aos_ms, 1000, pts.as_mut_ptr(), 10),
                E_ARG
            );
            assert_eq!(
                sbx_satup_plan(5, p.aos_ms, p.los_ms, 1000, pts.as_mut_ptr(), 10),
                E_INDEX
            );
            assert_eq!(sbx_satup_at(0, p.aos_ms, core::ptr::null_mut()), E_ARG);
        }
        assert_eq!(sbx_satup_c_m_s(), 299_792_458);
    }

    fn by_lib(ms: i64) -> (u32, u32) {
        let p = sat::birds::by_name("SO-50").unwrap().planner(1).unwrap();
        let s = model(0).unwrap();
        let o = observer().unwrap();
        let f = p.at(s, o, unix_ms_to_days(ms)).unwrap();
        (f.up_hz as u32, f.dn_hz as u32)
    }
}
