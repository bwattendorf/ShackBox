//! "About how long is left on the battery?" for ShackBox, from a stream of
//! readings (pack voltage, current draw, a receive/transmit flag and a
//! timestamp). Integer and fixed-point throughout: no floating point, no
//! allocation, no panics; the whole state is one `Copy` struct the caller
//! owns (so the firmware keeps it in its own memory).
//!
//! # What it does
//!
//! A key-up pulls the pack voltage down and the current up for a second or
//! two. If that transient fed straight into the estimate it would swing
//! wildly, so the receive and transmit readings are smoothed **separately**
//! (an exponential moving average each). The light-load receive voltage is
//! what maps to a state of charge; the transmit average is used only to
//! weight the current by how much of the time the radio is keyed.
//!
//! The measured receive voltage still sags a little under the receive
//! current, so it is corrected back toward a resting (open-circuit) voltage
//! with an internal-resistance estimate (learned from how far the voltage
//! drops between receive and transmit when both are seen, else a generic
//! default). That resting voltage is mapped to a state of charge with a
//! generic Li-ion discharge curve (2 cells in series for the 7.4 V pack),
//! and combined with the recent average current:
//!
//! ```text
//! minutes_left = state_of_charge * full_capacity_mAh * 60 / average_mA
//! ```
//!
//! # When it refuses
//!
//! A number is only as good as the data behind it, so the estimator says
//! *why* it cannot give one instead of guessing:
//!
//! - [`Status::Sparse`] — too few readings, or too short a span, to trust.
//! - [`Status::Implausible`] — the smoothed voltage is outside a real
//!   pack's range (a dead sensor, the wrong rail).
//! - [`Status::Unsettled`] — the voltage is swinging too much to read a
//!   steady state of charge from it.
//! - [`Status::Charging`] — the current is into the pack, or the voltage is
//!   climbing: it is charging, not discharging, so "time left" is
//!   meaningless.
//! - [`Status::NoLoad`] — the average draw is too small to divide by.
//! - [`Status::External`] — the radio is running on external DC, not the
//!   pack, so there is no pack runtime to report.
//!
//! # External DC
//!
//! The IC-705 runs either from the BP-272 pack or from external DC (the DC
//! jack, nominal 13.8 V, or USB-C power). The radio knows which from a
//! hardware power-source indicator, so the caller feeds external readings
//! through [`Estimator::push_external`] instead of [`Estimator::push`].
//! While the latest reading is external the estimator reports
//! [`Status::External`] rather than a bogus pack time; unplug the external
//! supply and ordinary [`Estimator::push`] readings resume the pack
//! estimate. External DC has its own plausible voltage range
//! ([`EXT_MIN_MV`]..=[`EXT_MAX_MV`]); its current is accepted but is not
//! used, since "time left" is only about the pack.
//!
//! # Confidence
//!
//! When there *is* a number, [`Estimator::confidence`] rates how far to
//! trust it ([`Confidence::Low`], [`Confidence::Medium`],
//! [`Confidence::High`]). It is higher with more data over a longer span, a
//! steady voltage, a state of charge near the reliable ends of the curve
//! rather than its flat middle, and an internal resistance that has been
//! measured (or a receive load light enough that the resistance barely
//! matters). It is `None` whenever the estimate is a refusal.
//!
//! # No wild jumps
//!
//! Even when a number is produced, the *shown* value is rate-limited
//! ([`Estimator::minutes`]): it may move only so far per real second, so a
//! single odd reading that slips past the filters cannot make the display
//! leap.
//!
//! All inputs are untrusted: voltages in millivolts, currents in
//! milliamps (negative means charge flowing into the pack), timestamps in
//! milliseconds of any monotonic clock. See `docs/PROVENANCE.md` for the
//! BP-272 figures and the generic curve, and `docs/cloud/battery-left.md`
//! for the model and its measured accuracy.

#![no_std]
#![forbid(unsafe_code)]

/// Fractional bits of the fixed-point smoothed values (value = real << Q).
const Q: u32 = 4;
/// 1 << Q, as the unit in fixed point.
const ONE: i32 = 1 << Q;

/// EWMA rate for the main receive smoothing (alpha = 1/8).
const A_RX: u32 = 3;
/// EWMA rate for the transmit smoothing (alpha = 1/4: a key-up is short, so
/// its average must settle inside the burst).
const A_TX: u32 = 2;
/// EWMA rate for the fast voltage tracker (alpha = 1/4).
const A_FAST: u32 = 2;
/// EWMA rate for the slow voltage tracker (alpha = 1/32).
const A_SLOW: u32 = 5;

/// Readings before a number is offered.
pub const MIN_READINGS: u32 = 4;
/// Span of data before a number is offered, milliseconds.
pub const MIN_SPAN_MS: u32 = 20_000;
/// A gap longer than this (radio off, clock jump) is not counted as load
/// time, and resets the rising-voltage trend.
pub const MAX_GAP_MS: u32 = 600_000;
/// The slow/fast voltage trackers may differ by at most this (mV) or the
/// pack is called unsettled.
pub const SWING_MV: i32 = 250;
/// Least average draw (mA) a "time left" is given for.
pub const MIN_AVG_MA: i32 = 20;
/// Lowest plausible pack voltage, mV (below it the reading is rejected).
pub const MIN_PLAUSIBLE_MV: i32 = 5_500;
/// Highest plausible pack voltage, mV.
pub const MAX_PLAUSIBLE_MV: i32 = 9_000;
/// Lowest plausible external-DC voltage, mV: covers USB-C power (~5 V) at
/// the low end. Below it an external reading is rejected.
pub const EXT_MIN_MV: i32 = 4_500;
/// Highest plausible external-DC voltage, mV: the IC-705's DC input is
/// 13.8 V nominal; this allows the top of its range with margin. See
/// `docs/PROVENANCE.md`.
pub const EXT_MAX_MV: i32 = 16_500;
/// Generic internal resistance of the 2-series pack, milliohms, used until
/// a key-up lets it be measured.
pub const R_DEFAULT_MOHM: u16 = 150;
/// Measured internal resistance is clamped to this range, milliohms.
pub const R_MIN_MOHM: u16 = 30;
pub const R_MAX_MOHM: u16 = 800;
/// Extra transmit current (mA) over receive needed before the resistance is
/// measured from the voltage drop.
const R_EST_DELTA_MA: i32 = 300;
/// The slow voltage tracker rising by more than this (mV) over a trend
/// window means the pack is charging.
const CHARGE_RISE_MV: i32 = 120;
/// How long between trend snapshots, milliseconds.
const TREND_WINDOW_MS: u32 = 60_000;
/// Hard ceiling on a reported estimate, minutes.
pub const MAX_MINUTES: i32 = 6_000;
/// How fast the shown estimate may move, minutes per real second.
const SLEW_MIN_PER_S: i32 = 2;
/// Elapsed time used for slewing is capped here (seconds) so a long gap
/// still cannot make the shown value leap.
const SLEW_MAX_S: i32 = 30;

/// Power source of the latest reading, stored in the state's one spare byte.
const SRC_BATTERY: u8 = 0;
const SRC_EXTERNAL: u8 = 1;

/// Confidence: the flat middle of the Li-ion curve (per-mille state of
/// charge between these, inclusive) reads SoC poorly, so a number there is
/// never [`Confidence::High`]. The steep ends are reliable.
const CONF_FLAT_LO: i32 = 200;
const CONF_FLAT_HI: i32 = 750;
/// Confidence: an internal-resistance guess barely matters when the receive
/// IR drop it corrects is no more than this (mV), so a never-measured
/// resistance does not lower confidence then.
const CONF_IR_OK_MV: i32 = 50;

/// BP-272 published minimum capacity, mAh (the conservative figure for
/// "time left"; the typical figure is 2000). See `docs/PROVENANCE.md`.
pub const BP272_MIN_MAH: u16 = 1_880;
/// BP-272 published typical capacity, mAh.
pub const BP272_TYP_MAH: u16 = 2_000;
/// The pack voltage at which the radio is treated as empty (near its
/// brown-out, a little above the 3.0 V/cell chemistry floor).
pub const DEFAULT_CUTOFF_MV: u16 = 6_500;

/// Why no estimate, or the estimate itself.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Status {
    /// Minutes of runtime left at the recent average draw.
    Ok(i32),
    /// Too few readings or too short a span yet.
    Sparse,
    /// Smoothed voltage outside a real pack's range.
    Implausible,
    /// Voltage swinging too much to read.
    Unsettled,
    /// Charging (current into the pack, or voltage climbing).
    Charging,
    /// Average draw too small to divide by.
    NoLoad,
    /// Running on external DC, not the pack: no pack runtime to report.
    External,
}

impl Status {
    /// For the C interface: minutes (>= 0) when known, else the negated
    /// error code (`SBX_BATT_E_*` in `shackbox_battery.h`).
    pub fn to_code(self) -> i32 {
        match self {
            Status::Ok(m) => m,
            Status::Sparse => -1,
            Status::Implausible => -2,
            Status::Unsettled => -3,
            Status::Charging => -4,
            Status::NoLoad => -5,
            Status::External => -6,
        }
    }
}

/// How far to trust a produced estimate. `None` from
/// [`Estimator::confidence`] means there is no number to rate.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Confidence {
    /// Thin data, a swinging voltage, the flat middle of the curve, or an
    /// unmeasured resistance under a meaningful load.
    Low,
    /// Some of those weaknesses, not all.
    Medium,
    /// Ample steady data, a reliable part of the curve, resistance settled.
    High,
}

impl Confidence {
    /// For the C interface: 0 low, 1 medium, 2 high.
    pub fn to_code(self) -> i32 {
        match self {
            Confidence::Low => 0,
            Confidence::Medium => 1,
            Confidence::High => 2,
        }
    }
}

/// Why a reading was rejected.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Reject {
    /// Voltage outside [`MIN_PLAUSIBLE_MV`]..=[`MAX_PLAUSIBLE_MV`].
    Voltage,
}

/// Generic Li-ion resting-voltage to state-of-charge curve for the 7.4 V
/// (2 cells in series) pack: pack millivolts ascending, per-mille state of
/// charge (0..1000) ascending. See `docs/PROVENANCE.md`. The middle of a
/// Li-ion curve is flat, so a mid-range number is approximate; the ends are
/// reliable, which is where the estimate matters most.
const CURVE: [(i32, i32); 13] = [
    (6_000, 0),
    (6_900, 20),
    (7_220, 50),
    (7_380, 100),
    (7_460, 200),
    (7_540, 300),
    (7_580, 400),
    (7_640, 500),
    (7_720, 600),
    (7_840, 700),
    (8_000, 800),
    (8_200, 900),
    (8_400, 1_000),
];

/// State of charge (per-mille, 0..1000) for a resting pack voltage, by
/// linear interpolation on [`CURVE`]. Below the first point is 0, above the
/// last is 1000.
pub fn soc_permille(mv: i32) -> i32 {
    let mut prev: Option<(i32, i32)> = None;
    for &(v, s) in CURVE.iter() {
        if mv <= v {
            return match prev {
                None => s,
                Some((pv, ps)) => {
                    // v > pv always (strictly ascending), so no divide by 0.
                    ps + (s - ps) * (mv - pv) / (v - pv)
                }
            };
        }
        prev = Some((v, s));
    }
    1_000
}

/// Round a fixed-point (<< Q) non-negative value to the nearest integer.
fn from_q(q: i32) -> i32 {
    (q + ONE / 2) >> Q
}

/// One step of an exponential moving average, in fixed point.
/// `old_q` and the result are the value << Q; `sample` is a plain integer.
fn ewma(old_q: i32, sample: i32, shift: u32) -> i32 {
    let target = sample << Q;
    old_q + ((target - old_q) >> shift)
}

/// The caller-owned estimator state. Plain integers, `#[repr(C)]` so the
/// firmware can hold it as `struct sbx_battery` and the layout is fixed.
/// Build one with [`Estimator::new`] or [`Estimator::bp272`], feed it with
/// [`Estimator::push`], and read [`Estimator::minutes`].
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Estimator {
    // Configuration.
    cap_mah: u32,
    // Smoothed state, fixed point (value << Q).
    rx_mv_q: i32,
    rx_ma_q: i32,
    tx_mv_q: i32,
    tx_ma_q: i32,
    fast_mv_q: i32,
    slow_mv_q: i32,
    slow_ref_q: i32,
    shown_min_q: i32,
    // Timing, milliseconds of the caller's monotonic clock.
    first_t_ms: u32,
    last_t_ms: u32,
    trend_t_ms: u32,
    shown_t_ms: u32,
    rx_time_ms: u32,
    tx_time_ms: u32,
    // Counts.
    rx_seen: u32,
    tx_seen: u32,
    // Smaller fields.
    cutoff_mv: u16,
    r_mohm: u16,
    have_first: u8,
    have_last: u8,
    have_shown: u8,
    /// Power source of the latest reading ([`SRC_BATTERY`]/[`SRC_EXTERNAL`]).
    last_src: u8,
}

impl Estimator {
    /// A fresh estimator for a pack of `capacity_mah` and `cutoff_mv`
    /// (the voltage treated as empty). Both are clamped to sane ranges.
    pub fn new(capacity_mah: u16, cutoff_mv: u16) -> Estimator {
        let cap = capacity_mah.clamp(100, 20_000);
        let cut = cutoff_mv.clamp(MIN_PLAUSIBLE_MV as u16, MAX_PLAUSIBLE_MV as u16);
        Estimator {
            cap_mah: u32::from(cap),
            rx_mv_q: 0,
            rx_ma_q: 0,
            tx_mv_q: 0,
            tx_ma_q: 0,
            fast_mv_q: 0,
            slow_mv_q: 0,
            slow_ref_q: 0,
            shown_min_q: 0,
            first_t_ms: 0,
            last_t_ms: 0,
            trend_t_ms: 0,
            shown_t_ms: 0,
            rx_time_ms: 0,
            tx_time_ms: 0,
            rx_seen: 0,
            tx_seen: 0,
            cutoff_mv: cut,
            r_mohm: 0,
            have_first: 0,
            have_last: 0,
            have_shown: 0,
            last_src: SRC_BATTERY,
        }
    }

    /// A fresh estimator for the BP-272 (minimum published capacity, the
    /// conservative choice for "time left").
    pub fn bp272() -> Estimator {
        Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV)
    }

    /// Drop the smoothed history and estimate but keep the configuration
    /// (as if the pack were just inserted).
    pub fn reset(&mut self) {
        *self = Estimator::new(
            u16::try_from(self.cap_mah).unwrap_or(BP272_MIN_MAH),
            self.cutoff_mv,
        );
    }

    /// The internal resistance in use (measured if learned, else default).
    pub fn r_mohm(&self) -> u16 {
        if self.r_mohm == 0 {
            R_DEFAULT_MOHM
        } else {
            self.r_mohm
        }
    }

    /// Feed one reading. `t_ms` is a monotonic clock; `mv` the pack voltage;
    /// `ma` the draw (negative = charging into the pack); `tx` whether the
    /// radio was transmitting. A voltage outside the plausible range is
    /// rejected and nothing is changed.
    pub fn push(&mut self, t_ms: u32, mv: i32, ma: i32, tx: bool) -> Result<(), Reject> {
        if !(MIN_PLAUSIBLE_MV..=MAX_PLAUSIBLE_MV).contains(&mv) {
            return Err(Reject::Voltage);
        }

        // Interval since the last reading, ignoring clock jumps and gaps.
        let gap = if self.have_last != 0 {
            let dt = t_ms.wrapping_sub(self.last_t_ms);
            if dt > MAX_GAP_MS {
                // Off for a while: do not count the gap as load, and let the
                // rising-voltage trend restart from here.
                self.trend_t_ms = t_ms;
                self.slow_ref_q = self.slow_mv_q;
                0
            } else {
                dt
            }
        } else {
            0
        };

        if tx {
            if self.tx_seen == 0 {
                self.tx_mv_q = mv << Q;
                self.tx_ma_q = ma << Q;
            } else {
                self.tx_mv_q = ewma(self.tx_mv_q, mv, A_TX);
                self.tx_ma_q = ewma(self.tx_ma_q, ma, A_TX);
            }
            self.tx_seen = self.tx_seen.saturating_add(1);
            self.tx_time_ms = self.tx_time_ms.saturating_add(gap);
        } else {
            if self.rx_seen == 0 {
                self.rx_mv_q = mv << Q;
                self.rx_ma_q = ma << Q;
                self.fast_mv_q = mv << Q;
                self.slow_mv_q = mv << Q;
                self.slow_ref_q = mv << Q;
                self.trend_t_ms = t_ms;
            } else {
                self.rx_mv_q = ewma(self.rx_mv_q, mv, A_RX);
                self.rx_ma_q = ewma(self.rx_ma_q, ma, A_RX);
                self.fast_mv_q = ewma(self.fast_mv_q, mv, A_FAST);
                self.slow_mv_q = ewma(self.slow_mv_q, mv, A_SLOW);
            }
            self.rx_seen = self.rx_seen.saturating_add(1);
            self.rx_time_ms = self.rx_time_ms.saturating_add(gap);
        }

        // Learn internal resistance from the receive-to-transmit voltage
        // drop when the load difference is large enough to be meaningful.
        if self.rx_seen > 0 && self.tx_seen > 0 {
            let drop_mv = from_q(self.rx_mv_q) - from_q(self.tx_mv_q);
            let rise_ma = from_q(self.tx_ma_q) - from_q(self.rx_ma_q);
            if drop_mv > 0 && rise_ma >= R_EST_DELTA_MA {
                let r = (drop_mv * 1_000) / rise_ma;
                let r = r.clamp(i32::from(R_MIN_MOHM), i32::from(R_MAX_MOHM));
                self.r_mohm = u16::try_from(r).unwrap_or(R_DEFAULT_MOHM);
            }
        }

        // Move the trend reference forward one window at a time.
        if self.have_last != 0 && t_ms.wrapping_sub(self.trend_t_ms) >= TREND_WINDOW_MS {
            self.slow_ref_q = self.slow_mv_q;
            self.trend_t_ms = t_ms;
        }

        if self.have_first == 0 {
            self.first_t_ms = t_ms;
            self.have_first = 1;
        }
        self.last_t_ms = t_ms;
        self.have_last = 1;
        self.last_src = SRC_BATTERY;
        Ok(())
    }

    /// Feed one reading taken while the radio runs on external DC (the DC
    /// jack or USB-C power), not the pack. `mv` is the supply voltage, `ma`
    /// the draw (kept for symmetry but not used: there is no pack runtime on
    /// external power). A voltage outside [`EXT_MIN_MV`]..=[`EXT_MAX_MV`] is
    /// rejected and nothing changes. While the latest reading is external,
    /// [`Estimator::estimate`] and [`Estimator::minutes`] report
    /// [`Status::External`]; the pack smoothing is left untouched, so a later
    /// [`Estimator::push`] resumes the pack estimate where it left off.
    pub fn push_external(&mut self, t_ms: u32, mv: i32, ma: i32) -> Result<(), Reject> {
        if !(EXT_MIN_MV..=EXT_MAX_MV).contains(&mv) {
            return Err(Reject::Voltage);
        }
        let _ = ma;
        // Mirror push()'s long-gap handling so returning to the pack after a
        // spell on external power does not read the gap as a voltage trend.
        if self.have_last != 0 {
            let dt = t_ms.wrapping_sub(self.last_t_ms);
            if dt > MAX_GAP_MS {
                self.trend_t_ms = t_ms;
                self.slow_ref_q = self.slow_mv_q;
            }
        }
        if self.have_first == 0 {
            self.first_t_ms = t_ms;
            self.have_first = 1;
        }
        self.last_t_ms = t_ms;
        self.have_last = 1;
        self.last_src = SRC_EXTERNAL;
        Ok(())
    }

    /// Whether the latest reading was taken on external DC.
    pub fn on_external(&self) -> bool {
        self.have_last != 0 && self.last_src == SRC_EXTERNAL
    }

    /// The resting (open-circuit) pack voltage in mV, corrected for the
    /// receive current and the internal resistance, or `None` before any
    /// receive reading.
    pub fn resting_mv(&self) -> Option<i32> {
        if self.rx_seen == 0 {
            return None;
        }
        let v = from_q(self.rx_mv_q);
        let i = from_q(self.rx_ma_q);
        // Add back the IR drop (only when discharging; i may be <= 0 if
        // charging, which the estimate catches separately).
        let corr = if i > 0 {
            (i * i32::from(self.r_mohm())) / 1_000
        } else {
            0
        };
        Some(v + corr)
    }

    /// The load-weighted average draw in mA (receive and transmit weighted
    /// by how long each was seen), or `None` before any receive reading.
    pub fn average_ma(&self) -> Option<i32> {
        if self.rx_seen == 0 {
            return None;
        }
        let rt = i64::from(self.rx_time_ms);
        let tt = i64::from(self.tx_time_ms);
        if rt + tt == 0 {
            return Some(from_q(self.rx_ma_q));
        }
        let num = i64::from(self.rx_ma_q) * rt + i64::from(self.tx_ma_q) * tt;
        let avg_q = num / (rt + tt);
        // from_q on an i64, non-negative not guaranteed (charging): round
        // toward zero is fine here.
        let avg = (avg_q + i64::from(ONE / 2)) >> Q;
        Some(avg as i32)
    }

    /// The state of charge (per-mille, 0..1000) from the smoothed resting
    /// voltage, or why it cannot be read. This does not depend on the load,
    /// so it does not refuse for charging or no load; only
    /// [`Status::Sparse`], [`Status::Implausible`] and [`Status::Unsettled`]
    /// can come back here.
    pub fn soc(&self) -> Status {
        if self.rx_seen < MIN_READINGS || self.have_first == 0 {
            return Status::Sparse;
        }
        if self.last_t_ms.wrapping_sub(self.first_t_ms) < MIN_SPAN_MS {
            return Status::Sparse;
        }
        let rest = match self.resting_mv() {
            Some(v) => v,
            None => return Status::Sparse,
        };
        let measured = from_q(self.rx_mv_q);
        if !(MIN_PLAUSIBLE_MV..=MAX_PLAUSIBLE_MV).contains(&measured) {
            return Status::Implausible;
        }
        if (self.fast_mv_q - self.slow_mv_q).abs() > (SWING_MV << Q) {
            return Status::Unsettled;
        }
        Status::Ok(soc_permille(rest))
    }

    /// Everything but the rate limit: the fresh verdict from the current
    /// smoothed state.
    pub fn estimate(&self) -> Status {
        if self.on_external() {
            return Status::External;
        }
        let soc = match self.soc() {
            Status::Ok(s) => s,
            other => return other,
        };
        let rx_ma = from_q(self.rx_ma_q);
        if rx_ma <= 0 {
            return Status::Charging;
        }
        if (self.slow_mv_q - self.slow_ref_q) > (CHARGE_RISE_MV << Q) {
            return Status::Charging;
        }
        let avg = match self.average_ma() {
            Some(a) => a,
            None => return Status::Sparse,
        };
        if avg < MIN_AVG_MA {
            return Status::NoLoad;
        }
        let remaining_mah = i64::from(soc) * i64::from(self.cap_mah) / 1_000;
        let minutes = remaining_mah * 60 / i64::from(avg);
        let minutes = minutes.clamp(0, i64::from(MAX_MINUTES));
        Status::Ok(minutes as i32)
    }

    /// How far to trust the current estimate, or `None` when there is no
    /// number (any refusal, including external DC). Four independent
    /// weaknesses each cost a point: thin data (fewer than twice the minimum
    /// readings or span), a voltage still swinging (the fast and slow
    /// trackers more than half [`SWING_MV`] apart), the flat middle of the
    /// curve ([`CONF_FLAT_LO`]..=[`CONF_FLAT_HI`] per-mille, where volts map
    /// to charge poorly), and an unmeasured internal resistance under a
    /// receive load large enough for its guess to matter
    /// (> [`CONF_IR_OK_MV`] of IR drop). All clear → [`Confidence::High`],
    /// one or two → [`Confidence::Medium`], three or four → [`Confidence::Low`].
    pub fn confidence(&self) -> Option<Confidence> {
        let soc = match self.estimate() {
            Status::Ok(_) => match self.soc() {
                Status::Ok(s) => s,
                _ => return None,
            },
            _ => return None,
        };
        let span = self.last_t_ms.wrapping_sub(self.first_t_ms);
        let thin_data = self.rx_seen < 2 * MIN_READINGS || span < 2 * MIN_SPAN_MS;
        let swinging = (self.fast_mv_q - self.slow_mv_q).abs() > ((SWING_MV / 2) << Q);
        let on_flat = (CONF_FLAT_LO..=CONF_FLAT_HI).contains(&soc);
        let rx_ma = from_q(self.rx_ma_q);
        let ir_corr = if rx_ma > 0 {
            rx_ma * i32::from(self.r_mohm()) / 1_000
        } else {
            0
        };
        // r_mohm == 0 means never measured, still on the generic default.
        let r_unknown = self.r_mohm == 0 && ir_corr > CONF_IR_OK_MV;

        let penalty =
            u8::from(thin_data) + u8::from(swinging) + u8::from(on_flat) + u8::from(r_unknown);
        Some(match penalty {
            0 => Confidence::High,
            1 | 2 => Confidence::Medium,
            _ => Confidence::Low,
        })
    }

    /// The rate-limited estimate to show at `now_ms`: the same verdict as
    /// [`Estimator::estimate`], but when it is a number the shown value is
    /// held to [`SLEW_MIN_PER_S`] minutes per real second so it cannot leap.
    /// Returns [`Status::Ok`] with the shown minutes, or the refusal.
    pub fn minutes(&mut self, now_ms: u32) -> Status {
        match self.estimate() {
            Status::Ok(raw) => {
                let target_q = raw << Q;
                if self.have_shown == 0 {
                    self.shown_min_q = target_q;
                } else {
                    let dt_s = (now_ms.wrapping_sub(self.shown_t_ms) / 1_000) as i32;
                    let dt_s = dt_s.clamp(1, SLEW_MAX_S);
                    let allowed = (SLEW_MIN_PER_S * dt_s) << Q;
                    let lo = self.shown_min_q - allowed;
                    let hi = self.shown_min_q + allowed;
                    self.shown_min_q = target_q.clamp(lo, hi);
                }
                self.have_shown = 1;
                self.shown_t_ms = now_ms;
                Status::Ok(from_q(self.shown_min_q.max(0)))
            }
            other => {
                // A refusal does not erase the last shown value, but it does
                // reset the slew clock so the next number resumes gently.
                self.shown_t_ms = now_ms;
                other
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn soc_curve_is_monotone_and_bounded() {
        let mut last = -1;
        for mv in 5_000..=9_000 {
            let s = soc_permille(mv);
            assert!((0..=1_000).contains(&s));
            assert!(s >= last, "soc fell at {mv} mV");
            last = s;
        }
        assert_eq!(soc_permille(5_000), 0);
        assert_eq!(soc_permille(6_000), 0);
        assert_eq!(soc_permille(8_400), 1_000);
        assert_eq!(soc_permille(9_500), 1_000);
        // A midpoint interpolates between the table rows around it.
        let s = soc_permille(7_600);
        assert!((400..=500).contains(&s));
    }
}
