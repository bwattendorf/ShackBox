//! HF band conditions by day and night: an ESTIMATE from the solar flux,
//! the planetary K and A indices and NOAA's R and G scales, plus what
//! ShackBox's own decoders actually heard.
//!
//! None of the sources ShackBox reads publishes a per-band forecast, so
//! this is ShackBox's own simple rule (docs/HAMCLOCK_ENDPOINTS.md, "Band
//! conditions"), always labelled "estimate" in the JSON and on the page,
//! never shown as measured data. What it rests on:
//!
//! - The higher HF bands need more ionisation to be open, and the 10.7 cm
//!   flux (SFI) is the usual daily stand-in for it; low bands suffer
//!   daytime D-layer absorption and open at night. The flux thresholds
//!   below are ShackBox's own round numbers, not taken from any table.
//! - NOAA SWPC's space weather scales (public domain, swpc.noaa.gov/
//!   noaa-scales-explanation): R1-R2 radio blackouts degrade or briefly
//!   cut HF on the sunlit side, R3 and up black it out over wide areas
//!   for about an hour: R lowers the DAY column only. Geomagnetic storms
//!   (G1 = Kp 5 ... G5 = Kp 9) make HF fade, then sporadic, then
//!   impossible: G lowers both columns, more from G3 up.
//! - The planetary A index, by SWPC's usual words: 30-49 a minor storm,
//!   50 and up a major one: lowers both columns like G.
//!
//! The NOAA wording above is from memory of SWPC's scales table (not
//! re-read in the session that wrote this; see docs/HAMCLOCK_ENDPOINTS.md).
//!
//! The rule never improves with a higher K, A, R or G and never worsens
//! with a higher flux (tested). A band group where a decoder heard
//! stations recently is reported as heard; the page shows "heard" over
//! the estimate for the current half of the day.

use crate::spots::Spots;

/// Poor, fair or good.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub enum Cond {
    Poor = 0,
    Fair = 1,
    Good = 2,
}

impl Cond {
    pub fn name(self) -> &'static str {
        match self {
            Cond::Poor => "poor",
            Cond::Fair => "fair",
            Cond::Good => "good",
        }
    }

    fn from_level(l: i32) -> Cond {
        match l {
            i32::MIN..=0 => Cond::Poor,
            1 => Cond::Fair,
            _ => Cond::Good,
        }
    }
}

/// A group of HF bands shown as one row.
#[derive(Clone, Copy, Debug)]
pub struct Group {
    pub name: &'static str,
    /// kHz ranges of the bands in it (the widest ITU/US edges, as in
    /// [`crate::band`]).
    pub khz: &'static [(u32, u32)],
    /// The level by day and by night before any storm or blackout.
    day: Base,
    night: Base,
}

#[derive(Clone, Copy, Debug)]
enum Base {
    /// Always this level.
    Fixed(Cond),
    /// Fair from `fair` sfu, good from `good` sfu (0: never good).
    Sfi { fair: u16, good: u16 },
}

impl Base {
    fn level(self, sfi: u16) -> i32 {
        match self {
            Base::Fixed(c) => c as i32,
            Base::Sfi { fair, good } => {
                if good != 0 && sfi >= good {
                    2
                } else if sfi >= fair {
                    1
                } else {
                    0
                }
            }
        }
    }
}

/// The rows, lowest bands first.
pub const GROUPS: [Group; 5] = [
    Group {
        name: "160-80m",
        khz: &[(1_800, 2_000), (3_500, 4_000)],
        day: Base::Fixed(Cond::Poor),
        night: Base::Fixed(Cond::Good),
    },
    Group {
        name: "60-40m",
        khz: &[(5_250, 5_450), (7_000, 7_300)],
        day: Base::Fixed(Cond::Fair),
        night: Base::Fixed(Cond::Good),
    },
    Group {
        name: "30-20m",
        khz: &[(10_100, 10_150), (14_000, 14_350)],
        day: Base::Sfi { fair: 0, good: 80 },
        night: Base::Sfi { fair: 100, good: 0 },
    },
    Group {
        name: "17-15m",
        khz: &[(18_068, 18_168), (21_000, 21_450)],
        day: Base::Sfi {
            fair: 90,
            good: 120,
        },
        night: Base::Sfi { fair: 150, good: 0 },
    },
    Group {
        name: "12-10m",
        khz: &[(24_890, 24_990), (28_000, 29_700)],
        day: Base::Sfi {
            fair: 110,
            good: 150,
        },
        night: Base::Sfi { fair: 200, good: 0 },
    },
];

/// What the estimate is made from; `None` where unknown or too old.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Inputs {
    /// Solar flux, tenths of sfu. Without it there is no estimate.
    pub sfi_x10: Option<u16>,
    /// Planetary K, hundredths.
    pub kp_x100: Option<u16>,
    /// Planetary A.
    pub a: Option<u16>,
    /// NOAA R (radio blackout) and G (geomagnetic storm) scales now, 0..5.
    pub r: Option<u8>,
    pub g: Option<u8>,
}

/// How many levels a geomagnetic storm takes off (both columns).
fn geo_penalty(i: &Inputs) -> i32 {
    // G from the scale, else from Kp (G1 = Kp 5 ... G5 = Kp 9).
    let g =
        i.g.map(i32::from)
            .or_else(|| i.kp_x100.map(|k| (i32::from(k) / 100 - 4).max(0)));
    let from_g = match g {
        Some(0) | None => 0,
        Some(1 | 2) => 1,
        Some(_) => 2,
    };
    let from_a = match i.a {
        Some(50..) => 2,
        Some(30..) => 1,
        _ => 0,
    };
    from_g.max(from_a)
}

/// How many levels a radio blackout takes off (day only).
fn r_penalty(i: &Inputs) -> i32 {
    match i.r {
        Some(1 | 2) => 1,
        Some(3..) => 2,
        _ => 0,
    }
}

/// The (day, night) estimate for a group, or `None` without a flux.
pub fn estimate(g: &Group, i: &Inputs) -> Option<(Cond, Cond)> {
    let sfi = i.sfi_x10? / 10;
    let geo = geo_penalty(i);
    let day = g.day.level(sfi) - geo - r_penalty(i);
    let night = g.night.level(sfi) - geo;
    Some((Cond::from_level(day), Cond::from_level(night)))
}

/// Stations heard in a group: how many, and the newest one's age.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Heard {
    pub count: u16,
    pub newest_age: Option<u32>,
}

/// How recent a decode must be to count as "heard" (seconds).
pub const HEARD_WINDOW: u32 = 1800;

/// For each of [`GROUPS`], the stations in the table heard on its bands
/// within [`HEARD_WINDOW`] of `now` (any decoder; the frequency decides).
pub fn heard<const N: usize>(spots: &Spots<N>, now: u32) -> [Heard; GROUPS.len()] {
    let mut out = [Heard::default(); GROUPS.len()];
    for i in 0..N {
        let Some(s) = spots.get(i) else { continue };
        let age = now.saturating_sub(s.heard);
        if s.khz == 0 || age > HEARD_WINDOW {
            continue;
        }
        for (g, h) in GROUPS.iter().zip(out.iter_mut()) {
            if g.khz.iter().any(|(lo, hi)| (*lo..=*hi).contains(&s.khz)) {
                h.count = h.count.saturating_add(1);
                h.newest_age = Some(h.newest_age.map_or(age, |a| a.min(age)));
            }
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::spots::{Source, Spot};

    fn inp(sfi: u16, kp: Option<u16>, a: Option<u16>, r: Option<u8>, g: Option<u8>) -> Inputs {
        Inputs {
            sfi_x10: Some(sfi * 10),
            kp_x100: kp,
            a,
            r,
            g,
        }
    }

    fn all_inputs() -> Vec<Inputs> {
        let mut v = Vec::new();
        for sfi in (60..=260).step_by(10) {
            for kp in [
                None,
                Some(0),
                Some(300),
                Some(467),
                Some(500),
                Some(633),
                Some(700),
                Some(900),
            ] {
                for a in [
                    None,
                    Some(2),
                    Some(29),
                    Some(30),
                    Some(49),
                    Some(50),
                    Some(200),
                ] {
                    for r in [None, Some(0), Some(1), Some(2), Some(3), Some(5)] {
                        for g in [None, Some(0), Some(1), Some(3), Some(5)] {
                            v.push(inp(sfi, kp, a, r, g));
                        }
                    }
                }
            }
        }
        v
    }

    #[test]
    fn no_flux_no_estimate() {
        for g in &GROUPS {
            assert_eq!(
                estimate(
                    g,
                    &Inputs {
                        kp_x100: Some(100),
                        ..Inputs::default()
                    }
                ),
                None
            );
        }
    }

    #[test]
    fn quiet_sun_and_busy_sun() {
        let quiet = inp(70, Some(100), Some(4), Some(0), Some(0));
        let busy = inp(180, Some(100), Some(4), Some(0), Some(0));
        let e = |i: &Inputs| {
            GROUPS
                .iter()
                .map(|g| estimate(g, i).unwrap())
                .collect::<Vec<_>>()
        };
        use Cond::*;
        assert_eq!(
            e(&quiet),
            [
                (Poor, Good),
                (Fair, Good),
                (Fair, Poor),
                (Poor, Poor),
                (Poor, Poor)
            ]
        );
        assert_eq!(
            e(&busy),
            [
                (Poor, Good),
                (Fair, Good),
                (Good, Fair),
                (Good, Fair),
                (Good, Poor)
            ]
        );
    }

    #[test]
    fn more_flux_never_worse() {
        for i in all_inputs() {
            let mut up = i;
            up.sfi_x10 = i.sfi_x10.map(|s| s + 100);
            for g in &GROUPS {
                let (a, b) = (estimate(g, &i).unwrap(), estimate(g, &up).unwrap());
                assert!(b.0 >= a.0 && b.1 >= a.1, "{g:?} {i:?}");
            }
        }
    }

    #[test]
    fn higher_k_a_r_or_g_never_better() {
        let worse = |i: &Inputs| -> Vec<Inputs> {
            let mut v = Vec::new();
            let mut x = *i;
            x.kp_x100 = Some(i.kp_x100.map_or(900, |k| (k + 100).min(900)));
            v.push(x);
            let mut x = *i;
            x.a = Some(i.a.map_or(400, |a| a + 20));
            v.push(x);
            let mut x = *i;
            x.r = Some(i.r.map_or(5, |r| (r + 1).min(5)));
            v.push(x);
            let mut x = *i;
            x.g = Some(i.g.map_or(5, |g| (g + 1).min(5)));
            v.push(x);
            v
        };
        for i in all_inputs() {
            for g in &GROUPS {
                let base = estimate(g, &i).unwrap();
                for w in worse(&i) {
                    let e = estimate(g, &w).unwrap();
                    assert!(e.0 <= base.0 && e.1 <= base.1, "{g:?} {i:?} -> {w:?}");
                }
            }
        }
    }

    #[test]
    fn blackouts_hit_the_day_only_and_storms_both() {
        let calm = inp(200, Some(100), Some(4), Some(0), Some(0));
        let mut r3 = calm;
        r3.r = Some(3);
        let mut g3 = calm;
        g3.g = Some(3);
        for g in &GROUPS {
            let (c, r, s) = (
                estimate(g, &calm).unwrap(),
                estimate(g, &r3).unwrap(),
                estimate(g, &g3).unwrap(),
            );
            assert_eq!(r.1, c.1, "R leaves the night alone: {}", g.name);
            assert_eq!(r.0, Cond::Poor, "R3 blacks out the day: {}", g.name);
            assert_eq!(
                s,
                (Cond::Poor, Cond::Poor),
                "G3 takes two levels: {}",
                g.name
            );
        }
        // Kp alone stands for G when the scale is missing.
        let mut kp7 = calm;
        kp7.g = None;
        kp7.kp_x100 = Some(700);
        assert_eq!(estimate(&GROUPS[1], &kp7), Some((Cond::Poor, Cond::Poor)));
    }

    #[test]
    fn heard_counts_by_band_and_window() {
        let mut t: Spots<8> = Spots::new();
        let s = |c: &[u8], khz, at| {
            Spot::at_grid(c, b"FN42", Source::Ft8, at)
                .unwrap()
                .with_signal(khz, None)
        };
        t.add(s(b"N0AAA", 14_074, 1000));
        t.add(s(b"N0BBB", 10_136, 900));
        t.add(s(b"N0CCC", 7_074, 100)); // too old at 2000 (1900 s)
        t.add(s(b"N0DDD", 28_074, 1990));
        t.add(s(b"N0EEE", 144_174, 1990)); // 2 m: no HF group
        t.add(Spot::at_grid(b"N0FFF", b"FN42", Source::Wspr, 1990).unwrap()); // no frequency
        let h = heard(&t, 2000);
        assert_eq!(
            h[2],
            Heard {
                count: 2,
                newest_age: Some(1000)
            }
        );
        assert_eq!(h[1], Heard::default());
        assert_eq!(
            h[4],
            Heard {
                count: 1,
                newest_age: Some(10)
            }
        );
        assert_eq!(h[0].count + h[3].count, 0);
        // Exactly at the window still counts.
        assert_eq!(heard(&t, 1900)[1].count, 1);
    }
}
