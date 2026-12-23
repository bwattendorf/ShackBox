//! Turn a wanted bearing into the next rotator target.
//!
//! The caller feeds a bearing (a satellite's azimuth and elevation from
//! `crates/sat`, or a fixed azimuth to a station with any elevation) and
//! the tracker returns the position to command, which then goes to
//! [`crate::gs232`] or [`crate::spid`]. It applies:
//!
//! - **soft limits**: azimuth and elevation stay inside the rotator's
//!   range; an elevation below the minimum (the satellite has set) or an
//!   azimuth no in-range position can reach is reported, not commanded;
//! - the **360 / 450 overlap rule**: a bearing is congruent to a rotator
//!   position modulo 360 degrees, so on a controller with an overlap range
//!   (e.g. a 0..450 rotator, where 0..90 can also be reached at 360..450)
//!   the tracker picks the congruent position that moves least from where
//!   it last pointed, which keeps a pass through north from unwrapping the
//!   cable when the range allows it;
//! - a **deadband**: a new command is issued only when the chosen target
//!   differs from the last one by at least the deadband on azimuth or
//!   elevation, so a jittery az/el source does not make the rotator chase
//!   noise.
//!
//! All angles are centidegrees.

use crate::AzEl;

/// One turn of the azimuth circle, centidegrees.
const TURN: i32 = 36000;

/// The rotator's soft limits, centidegrees.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Limits {
    pub az_min_cdeg: i32,
    pub az_max_cdeg: i32,
    pub el_min_cdeg: i32,
    pub el_max_cdeg: i32,
}

impl Limits {
    /// A plain 360-degree azimuth rotator (0..=360 deg), elevation 0..=180.
    pub const AZ360: Limits = Limits {
        az_min_cdeg: 0,
        az_max_cdeg: 36000,
        el_min_cdeg: 0,
        el_max_cdeg: 18000,
    };
    /// A 450-degree azimuth rotator with a 90-degree overlap (0..=450 deg),
    /// elevation 0..=180.
    pub const AZ450: Limits = Limits {
        az_min_cdeg: 0,
        az_max_cdeg: 45000,
        el_min_cdeg: 0,
        el_max_cdeg: 18000,
    };
}

/// Why a bearing could not be commanded.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Reason {
    /// The elevation is below the rotator's lowest (the target has set, or
    /// is below the horizon).
    ElBelowMin,
    /// The elevation is above the rotator's highest.
    ElAboveMax,
    /// No azimuth within the limits is congruent to the bearing.
    AzUnreachable,
}

/// What the tracker decided for one bearing.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Plan {
    /// Command this target (azimuth already resolved to an in-range rotator
    /// position).
    Move(AzEl),
    /// Within the deadband of the last command: send nothing.
    Hold,
    /// The bearing cannot be commanded; the caller should stop or park.
    Blocked(Reason),
}

/// Follows a bearing, remembering the last position it commanded.
#[derive(Clone, Copy, Debug)]
pub struct Tracker {
    limits: Limits,
    deadband_cdeg: i32,
    last: Option<AzEl>,
}

impl Tracker {
    /// A tracker for `limits`, issuing a new command only when the target
    /// moves at least `deadband_cdeg` on an axis (negative is treated as 0,
    /// which commands every change).
    pub const fn new(limits: Limits, deadband_cdeg: i32) -> Self {
        let deadband_cdeg = if deadband_cdeg < 0 { 0 } else { deadband_cdeg };
        Tracker {
            limits,
            deadband_cdeg,
            last: None,
        }
    }

    /// The limits this tracker uses.
    pub fn limits(&self) -> Limits {
        self.limits
    }

    /// The last position commanded, if any.
    pub fn last(&self) -> Option<AzEl> {
        self.last
    }

    /// Forget the last command. The next [`step`](Self::step) then always
    /// issues a `Move` and chooses the overlap side from the bearing
    /// itself — call it at the start of a new pass.
    pub fn reset(&mut self) {
        self.last = None;
    }

    /// Decide what to do for one bearing (`bearing_cdeg` is a compass
    /// azimuth, any integer; it is reduced to 0..360) and elevation.
    pub fn step(&mut self, bearing_cdeg: i32, el_cdeg: i32) -> Plan {
        if el_cdeg < self.limits.el_min_cdeg {
            return Plan::Blocked(Reason::ElBelowMin);
        }
        if el_cdeg > self.limits.el_max_cdeg {
            return Plan::Blocked(Reason::ElAboveMax);
        }
        let b = bearing_cdeg.rem_euclid(TURN);
        let reference = match self.last {
            Some(p) => p.az_cdeg,
            None => b.clamp(self.limits.az_min_cdeg, self.limits.az_max_cdeg),
        };
        let Some(az) = self.pick_az(b, reference) else {
            return Plan::Blocked(Reason::AzUnreachable);
        };
        let target = AzEl {
            az_cdeg: az,
            el_cdeg,
        };
        if let Some(prev) = self.last {
            if (target.az_cdeg - prev.az_cdeg).abs() < self.deadband_cdeg
                && (target.el_cdeg - prev.el_cdeg).abs() < self.deadband_cdeg
            {
                return Plan::Hold;
            }
        }
        self.last = Some(target);
        Plan::Move(target)
    }

    /// The in-range rotator position congruent to bearing `b` (0..36000)
    /// nearest to `reference`, or `None` if none is in range.
    fn pick_az(&self, b: i32, reference: i32) -> Option<i32> {
        let mut best: Option<i32> = None;
        let mut k = -2;
        while k <= 2 {
            let cand = b + k * TURN;
            k += 1;
            if cand < self.limits.az_min_cdeg || cand > self.limits.az_max_cdeg {
                continue;
            }
            match best {
                None => best = Some(cand),
                Some(cur) => {
                    if (cand - reference).abs() < (cur - reference).abs() {
                        best = Some(cand);
                    }
                }
            }
        }
        best
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn moved(p: Plan) -> AzEl {
        match p {
            Plan::Move(t) => t,
            other => panic!("expected Move, got {other:?}"),
        }
    }

    #[test]
    fn first_step_points_at_bearing() {
        let mut t = Tracker::new(Limits::AZ450, 50);
        assert_eq!(
            moved(t.step(12000, 3000)),
            AzEl {
                az_cdeg: 12000,
                el_cdeg: 3000
            }
        );
        assert_eq!(
            t.last(),
            Some(AzEl {
                az_cdeg: 12000,
                el_cdeg: 3000
            })
        );
    }

    #[test]
    fn deadband_holds_small_changes() {
        let mut t = Tracker::new(Limits::AZ450, 100); // 1 degree
        t.step(12000, 3000);
        // 0.5 deg az, 0.5 deg el: both inside the 1 deg deadband.
        assert_eq!(t.step(12050, 3050), Plan::Hold);
        // Still Hold: deadband is measured against the last COMMAND.
        assert_eq!(t.step(12090, 3090), Plan::Hold);
        // 1.0 deg az crosses the deadband.
        assert_eq!(
            moved(t.step(12100, 3000)),
            AzEl {
                az_cdeg: 12100,
                el_cdeg: 3000
            }
        );
    }

    #[test]
    fn deadband_on_either_axis() {
        let mut t = Tracker::new(Limits::AZ450, 100);
        t.step(10000, 1000);
        // az unchanged, el jumps 2 deg -> Move.
        assert_eq!(moved(t.step(10000, 1200)).el_cdeg, 1200);
    }

    #[test]
    fn zero_deadband_commands_every_change() {
        let mut t = Tracker::new(Limits::AZ450, 0);
        t.step(10000, 1000);
        assert_eq!(moved(t.step(10001, 1000)).az_cdeg, 10001);
    }

    #[test]
    fn elevation_below_min_is_blocked() {
        let mut t = Tracker::new(Limits::AZ450, 50);
        assert_eq!(t.step(10000, -1), Plan::Blocked(Reason::ElBelowMin));
        // Nothing was committed.
        assert_eq!(t.last(), None);
    }

    #[test]
    fn elevation_above_max_is_blocked() {
        let mut t = Tracker::new(Limits::AZ450, 50);
        assert_eq!(t.step(10000, 18001), Plan::Blocked(Reason::ElAboveMax));
    }

    #[test]
    fn bearing_is_reduced_modulo_360() {
        let mut t = Tracker::new(Limits::AZ360, 0);
        // 370 deg -> 10 deg.
        assert_eq!(moved(t.step(37000, 1000)).az_cdeg, 1000);
        t.reset();
        // -10 deg -> 350 deg.
        assert_eq!(moved(t.step(-1000, 1000)).az_cdeg, 35000);
    }

    #[test]
    fn overlap_450_avoids_unwrap_through_north() {
        let mut t = Tracker::new(Limits::AZ450, 10);
        // Pointing near 350 deg.
        t.step(35000, 2000);
        // Target now 10 deg. On a 450 rotator it should go to 370 deg
        // (a 20 deg move), not swing back to 10 deg (a 340 deg move).
        let m = moved(t.step(1000, 2000));
        assert_eq!(m.az_cdeg, 37000);
    }

    #[test]
    fn overlap_360_must_unwrap() {
        let mut t = Tracker::new(Limits::AZ360, 10);
        t.step(35000, 2000);
        // No overlap: 10 deg is only reachable at 10 deg, a 340 deg move.
        let m = moved(t.step(1000, 2000));
        assert_eq!(m.az_cdeg, 1000);
    }

    #[test]
    fn overlap_picks_lower_side_when_coming_from_low() {
        let mut t = Tracker::new(Limits::AZ450, 10);
        // Pointing near 20 deg.
        t.step(2000, 2000);
        // Target 30 deg: 30 deg (10 deg move) beats 390 deg (360 deg move).
        assert_eq!(moved(t.step(3000, 2000)).az_cdeg, 3000);
    }

    #[test]
    fn az_unreachable_outside_limits() {
        // A narrow azimuth window (100..200 deg only); a bearing of 300 deg
        // is congruent to nothing inside it.
        let lim = Limits {
            az_min_cdeg: 10000,
            az_max_cdeg: 20000,
            el_min_cdeg: 0,
            el_max_cdeg: 18000,
        };
        let mut t = Tracker::new(lim, 10);
        assert_eq!(t.step(30000, 1000), Plan::Blocked(Reason::AzUnreachable));
        // A bearing inside the window is fine.
        assert_eq!(moved(t.step(15000, 1000)).az_cdeg, 15000);
    }

    #[test]
    fn reset_rechooses_overlap_from_bearing() {
        let mut t = Tracker::new(Limits::AZ450, 10);
        t.step(35000, 2000);
        let a = moved(t.step(1000, 2000)); // 370 deg via overlap
        assert_eq!(a.az_cdeg, 37000);
        t.reset();
        // After a reset the bearing chooses its own side: 10 deg -> 10 deg.
        assert_eq!(moved(t.step(1000, 2000)).az_cdeg, 1000);
    }

    // A made-up satellite pass: rises in the north-west, climbs over the
    // top near due north (so the azimuth sweeps through 360/0, increasing),
    // sets in the north-east. Azimuth and elevation are in centidegrees,
    // roughly every 30 s of a ~10 min pass. Approaching the boundary from
    // the high side is where a 450 rotator's overlap earns its keep.
    const PASS: &[(i32, i32)] = &[
        (31000, 0), // AOS, NW horizon (310 deg)
        (32000, 900),
        (33200, 2000),
        (34400, 3600),
        (35300, 5500),
        (35800, 7200),
        (100, 8300), // near north, near zenith (crossed 360 -> 0)
        (900, 8200),
        (2000, 6600),
        (2900, 4700),
        (3600, 3000),
        (4100, 1600),
        (4400, 600),
        (4500, 0), // LOS, NE horizon (45 deg)
    ];

    /// Largest single azimuth move commanded over the pass, centidegrees.
    fn max_az_step(limits: Limits) -> i32 {
        let mut t = Tracker::new(limits, 20);
        let mut prev: Option<i32> = None;
        let mut worst = 0;
        for &(az, el) in PASS {
            if let Plan::Move(m) = t.step(az, el) {
                if let Some(p) = prev {
                    worst = worst.max((m.az_cdeg - p).abs());
                }
                prev = Some(m.az_cdeg);
                // Every commanded azimuth stays inside the limits.
                assert!(m.az_cdeg >= limits.az_min_cdeg && m.az_cdeg <= limits.az_max_cdeg);
            }
        }
        worst
    }

    #[test]
    fn pass_on_450_never_unwraps() {
        // Approaching north from the high side, the overlap lets the
        // crossing (358 deg -> 1 deg) be reached at 361 deg, a ~3 deg move,
        // so every commanded step stays small.
        let worst = max_az_step(Limits::AZ450);
        assert!(worst < 2000, "unexpected large swing: {worst} cdeg");
    }

    #[test]
    fn pass_on_360_unwraps_once() {
        // On a 360 rotator the same crossing forces one large swing
        // (~357 deg) because 1 deg cannot be reached as 1+360.
        let worst = max_az_step(Limits::AZ360);
        assert!(worst > 30000, "expected one big unwrap, got {worst} cdeg");
    }

    #[test]
    fn pass_blocks_below_horizon_then_resumes() {
        let mut t = Tracker::new(Limits::AZ450, 20);
        // Before AOS: elevation below 0.
        assert_eq!(t.step(31000, -500), Plan::Blocked(Reason::ElBelowMin));
        assert_eq!(t.last(), None);
        // AOS: first real sample commands a Move.
        assert!(matches!(t.step(31000, 0), Plan::Move(_)));
        // After LOS: blocked again, last command preserved.
        let before = t.last();
        assert_eq!(t.step(4500, -100), Plan::Blocked(Reason::ElBelowMin));
        assert_eq!(t.last(), before);
    }
}
