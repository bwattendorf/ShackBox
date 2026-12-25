//! The NCDXF/IARU International Beacon Project schedule and station table.
//!
//! Eighteen beacons share five HF bands. Every three minutes each beacon
//! transmits once on each band: it sends on 14.100 MHz for ten seconds,
//! then 18.110, 21.150, 24.930 and 28.200 MHz, each ten seconds later. So
//! at any instant one beacon is transmitting on each of the five bands, and
//! the whole set steps round in a 180-second (18 x 10 s) cycle that is
//! aligned to the top of the UTC hour (slot 0 at mm:ss 00:00, 03:00, ...).
//!
//! Source: the published NCDXF/IARU timetable (ncdxf.org/beacon), station
//! locations from the project's beacon-locations list. See
//! docs/PROVENANCE.md. Nothing here is taken from any program's code.

use crate::geo::Point;

/// Seconds a beacon holds each band before stepping to the next.
pub const SLOT_SECS: u32 = 10;
/// Beacons in the project; also the slots in one cycle.
pub const N_BEACONS: usize = 18;
/// HF bands the project uses.
pub const N_BANDS: usize = 5;
/// Length of one full cycle, seconds (`N_BEACONS * SLOT_SECS`).
pub const CYCLE_SECS: u32 = N_BEACONS as u32 * SLOT_SECS;

/// One of the five project bands, newest-first (the band a beacon starts a
/// cycle on is 20 m).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Band {
    M20,
    M17,
    M15,
    M12,
    M10,
}

/// The bands in transmission order (a beacon reaches them in this order).
pub const BANDS: [Band; N_BANDS] = [Band::M20, Band::M17, Band::M15, Band::M12, Band::M10];

impl Band {
    /// The band's representative dial frequency in kHz (the beacon's
    /// transmit frequency on that band).
    pub const fn khz(self) -> u32 {
        match self {
            Band::M20 => 14_100,
            Band::M17 => 18_110,
            Band::M15 => 21_150,
            Band::M12 => 24_930,
            Band::M10 => 28_200,
        }
    }

    /// A short label ("20m" .. "10m").
    pub const fn name(self) -> &'static str {
        match self {
            Band::M20 => "20m",
            Band::M17 => "17m",
            Band::M15 => "15m",
            Band::M12 => "12m",
            Band::M10 => "10m",
        }
    }

    /// 0 for 20 m up to 4 for 10 m: how many 10-second steps after 20 m a
    /// beacon reaches this band.
    pub const fn index(self) -> usize {
        match self {
            Band::M20 => 0,
            Band::M17 => 1,
            Band::M15 => 2,
            Band::M12 => 3,
            Band::M10 => 4,
        }
    }

    /// The band for an index 0..=4, or `None`.
    pub const fn from_index(i: usize) -> Option<Band> {
        match i {
            0 => Some(Band::M20),
            1 => Some(Band::M17),
            2 => Some(Band::M15),
            3 => Some(Band::M12),
            4 => Some(Band::M10),
            _ => None,
        }
    }
}

/// A beacon station: its current callsign, the town or site, and the
/// published position as micro-degrees.
#[derive(Clone, Copy, Debug)]
pub struct Beacon {
    pub call: &'static str,
    pub qth: &'static str,
    pub point: Point,
}

/// The eighteen beacons in schedule order: index `i` is the station that
/// transmits on 14.100 MHz in the cycle's slot `i` (slot 0 = 4U1UN at the
/// top of the cycle). Callsigns from the NCDXF/IARU timetable; positions
/// from the project's beacon-locations list (see docs/PROVENANCE.md).
pub const BEACONS: [Beacon; N_BEACONS] = [
    Beacon {
        call: "4U1UN",
        qth: "United Nations, New York",
        point: Point::new(40_750_000, -73_966_667),
    },
    Beacon {
        call: "VE8AT",
        qth: "Eureka, Nunavut",
        point: Point::new(79_983_333, -85_950_000),
    },
    Beacon {
        call: "W6WX",
        qth: "Mt. Umunhum, California",
        point: Point::new(37_150_000, -121_900_000),
    },
    Beacon {
        call: "KH6RS",
        qth: "Laie, Hawaii",
        point: Point::new(21_633_333, -157_916_667),
    },
    Beacon {
        call: "ZL6B",
        qth: "Masterton, New Zealand",
        point: Point::new(-41_050_000, 175_600_000),
    },
    Beacon {
        call: "VK6RBP",
        qth: "Rolystone, Australia",
        point: Point::new(-32_100_000, 116_050_000),
    },
    Beacon {
        call: "JA2IGY",
        qth: "Mt. Asama, Japan",
        point: Point::new(34_450_000, 136_783_333),
    },
    Beacon {
        call: "RR9O",
        qth: "Novosibirsk, Russia",
        point: Point::new(54_983_333, 82_900_000),
    },
    Beacon {
        call: "VR2B",
        qth: "Hong Kong",
        point: Point::new(22_266_667, 114_183_333),
    },
    Beacon {
        call: "4S7B",
        qth: "Colombo, Sri Lanka",
        point: Point::new(6_900_000, 79_866_667),
    },
    Beacon {
        call: "ZS6DN",
        qth: "Pretoria, South Africa",
        point: Point::new(-25_900_000, 28_266_667),
    },
    Beacon {
        call: "5Z4B",
        qth: "Kilifi, Kenya",
        point: Point::new(-3_616_667, 39_833_333),
    },
    Beacon {
        call: "4X6TU",
        qth: "Tel Aviv, Israel",
        point: Point::new(32_100_000, 34_800_000),
    },
    Beacon {
        call: "OH2B",
        qth: "Espoo, Finland",
        point: Point::new(60_183_333, 24_833_333),
    },
    Beacon {
        call: "CS3B",
        qth: "Santo da Serra, Madeira",
        point: Point::new(32_716_667, -16_800_000),
    },
    Beacon {
        call: "LU4AA",
        qth: "Buenos Aires, Argentina",
        point: Point::new(-34_616_667, -58_350_000),
    },
    Beacon {
        call: "OA4B",
        qth: "Lima, Peru",
        point: Point::new(-12_066_667, -76_950_000),
    },
    Beacon {
        call: "YV5B",
        qth: "Caracas, Venezuela",
        point: Point::new(10_416_667, -66_850_000),
    },
];

/// The slot (0..=17) the cycle is in at `utc_secs` (Unix seconds, UTC).
/// The cycle repeats every 180 s aligned to the hour, so this is
/// `(utc_secs mod 180) / 10`.
pub fn slot_at(utc_secs: u32) -> usize {
    ((utc_secs % CYCLE_SECS) / SLOT_SECS) as usize
}

/// Seconds elapsed since the current beacon began its ten-second turn on
/// its current band (0..=9).
pub fn secs_into_slot(utc_secs: u32) -> u32 {
    utc_secs % SLOT_SECS
}

/// The index into [`BEACONS`] of the station transmitting on `band` at
/// `utc_secs`. The 20 m transmitter is the slot itself; each lower band is
/// the beacon that started its cycle one slot earlier, so the station on
/// `band` is `slot - band.index()` taken modulo 18.
pub fn beacon_on(utc_secs: u32, band: Band) -> usize {
    let slot = slot_at(utc_secs) as i32;
    (slot - band.index() as i32).rem_euclid(N_BEACONS as i32) as usize
}

/// The beacon index transmitting on each of the five bands at `utc_secs`,
/// in [`BANDS`] order (20, 17, 15, 12, 10 m).
pub fn on_now(utc_secs: u32) -> [usize; N_BANDS] {
    let mut out = [0usize; N_BANDS];
    let mut i = 0;
    while i < N_BANDS {
        out[i] = beacon_on(utc_secs, BANDS[i]);
        i += 1;
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn eighteen_beacons_unique_calls() {
        assert_eq!(BEACONS.len(), N_BEACONS);
        for (i, a) in BEACONS.iter().enumerate() {
            for b in &BEACONS[(i + 1)..] {
                assert_ne!(a.call, b.call, "duplicate call");
            }
            assert!(!a.call.is_empty());
            assert!(!a.qth.is_empty());
        }
    }

    #[test]
    fn bands_table() {
        assert_eq!(Band::M20.khz(), 14_100);
        assert_eq!(Band::M10.khz(), 28_200);
        for (i, b) in BANDS.iter().enumerate() {
            assert_eq!(b.index(), i);
            assert_eq!(Band::from_index(i), Some(*b));
        }
        assert_eq!(Band::from_index(5), None);
    }

    #[test]
    fn slot_at_cycle_edges() {
        assert_eq!(slot_at(0), 0);
        assert_eq!(slot_at(9), 0);
        assert_eq!(slot_at(10), 1);
        assert_eq!(slot_at(179), 17);
        assert_eq!(slot_at(180), 0); // next cycle
        assert_eq!(secs_into_slot(0), 0);
        assert_eq!(secs_into_slot(7), 7);
        assert_eq!(secs_into_slot(10), 0);
    }

    #[test]
    fn minute_hour_and_day_edges_align() {
        // A minute is not a multiple of 10 s times 18, so the slot at the
        // top of each minute walks: 0 at 00:00, 6 at 01:00 (60 s), etc.
        assert_eq!(slot_at(60), 6);
        assert_eq!(slot_at(120), 12);
        // 180 s divides an hour and a day exactly, so the top of each hour
        // and each UTC day is slot 0.
        assert_eq!(slot_at(3600), 0);
        assert_eq!(slot_at(7200), 0);
        assert_eq!(slot_at(86_400), 0);
        // One second before a day boundary is the last part of slot 17.
        assert_eq!(slot_at(86_399), 17);
        // A real Unix time at a known second: 946684800 = 2000-01-01
        // 00:00:00 UTC, a multiple of 180, so slot 0.
        assert_eq!(946_684_800 % CYCLE_SECS, 0);
        assert_eq!(slot_at(946_684_800), 0);
    }

    #[test]
    fn on_now_at_top_of_cycle() {
        // Slot 0: 20 m is 4U1UN (index 0); each lower band is one slot
        // earlier, wrapping back from the end of the list.
        let on = on_now(0);
        assert_eq!(on, [0, 17, 16, 15, 14]);
        assert_eq!(BEACONS[on[0]].call, "4U1UN"); // 20 m
        assert_eq!(BEACONS[on[4]].call, "CS3B"); // 10 m (slot -4)
    }

    #[test]
    fn on_now_mid_cycle_and_wrap() {
        // Slot 2 (t = 20 s): 20 m W6WX (2), 17 m VE8AT (1), 15 m 4U1UN (0),
        // 12 m wraps to YV5B (17), 10 m OA4B (16).
        let on = on_now(20);
        assert_eq!(on, [2, 1, 0, 17, 16]);
        assert_eq!(BEACONS[on[2]].call, "4U1UN");
        assert_eq!(BEACONS[on[3]].call, "YV5B");
        // beacon_on agrees with on_now band by band.
        for (i, band) in BANDS.iter().enumerate() {
            assert_eq!(beacon_on(20, *band), on[i]);
        }
    }

    #[test]
    fn every_band_has_a_different_beacon_at_each_instant() {
        // Across a whole cycle, the five simultaneous transmitters are
        // always five distinct stations (18 >= 5, consecutive slots).
        for t in 0..CYCLE_SECS {
            let on = on_now(t);
            for i in 0..N_BANDS {
                for j in (i + 1)..N_BANDS {
                    assert_ne!(on[i], on[j], "same beacon twice at t={t}");
                }
            }
        }
    }

    #[test]
    fn a_beacon_steps_down_the_bands_each_slot() {
        // 4U1UN (index 0) is on 20 m at slot 0, 17 m at slot 1 (t=10),
        // 15 m at slot 2 (t=20), 12 m at slot 3, 10 m at slot 4, then
        // silent until the next cycle.
        assert_eq!(beacon_on(0, Band::M20), 0);
        assert_eq!(beacon_on(10, Band::M17), 0);
        assert_eq!(beacon_on(20, Band::M15), 0);
        assert_eq!(beacon_on(30, Band::M12), 0);
        assert_eq!(beacon_on(40, Band::M10), 0);
        // At slot 5 (t=50) 4U1UN is on none of the five bands.
        let on = on_now(50);
        assert!(!on.contains(&0), "4U1UN should be idle at t=50");
    }
}
