//! "Which did I hear" table. The operator reports a signal level on each
//! of the five bands at a moment; this says which beacon was transmitting
//! on that band then, and the distance and bearing to it from the
//! operator's own position, so the reading can be logged against the right
//! station. The level is the operator's own number (S-units, a dB figure,
//! whatever the page uses) and is only carried through, never interpreted.
//!
//! No transmit, no network: it reads the schedule and does geometry only.

use crate::geo::{bearing_deg, distance_km, Point};
use crate::schedule::{beacon_on, BANDS, BEACONS, N_BANDS};

/// One band's entry: the beacon that was on it, the operator's level, and
/// the path from the operator to that beacon.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Heard {
    /// Band index 0..=4 ([`crate::schedule::BANDS`] order).
    pub band: usize,
    /// Index into [`BEACONS`].
    pub beacon: usize,
    /// The operator's reported level for this band (carried through).
    pub level: i16,
    /// Great-circle distance from the operator to the beacon, km.
    pub dist_km: u32,
    /// Initial bearing from the operator to the beacon, whole degrees.
    pub bearing_deg: u16,
}

/// Fill `out` (five entries, [`BANDS`] order) with the beacon on each band
/// at `utc_secs`, the matching `levels[band]`, and the distance and
/// bearing from `from` to that beacon.
pub fn table(utc_secs: u32, from: Point, levels: &[i16; N_BANDS], out: &mut [Heard; N_BANDS]) {
    for i in 0..N_BANDS {
        let beacon = beacon_on(utc_secs, BANDS[i]);
        let p = BEACONS[beacon].point;
        out[i] = Heard {
            band: i,
            beacon,
            level: levels[i],
            dist_km: distance_km(from, p),
            bearing_deg: bearing_deg(from, p),
        };
    }
}

/// Sort `rows` in place by level, strongest first (a stable insertion sort,
/// fine for five rows). Ties keep their band order.
pub fn rank_by_level(rows: &mut [Heard]) {
    for i in 1..rows.len() {
        let mut j = i;
        while j > 0 && rows[j - 1].level < rows[j].level {
            rows.swap(j - 1, j);
            j -= 1;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::geo::to_point;

    #[test]
    fn table_matches_schedule_and_carries_levels() {
        let from = to_point(b"FN42").unwrap();
        let levels = [5i16, 3, 9, 0, -1];
        let mut out = [Heard {
            band: 0,
            beacon: 0,
            level: 0,
            dist_km: 0,
            bearing_deg: 0,
        }; N_BANDS];
        // At t=20 (slot 2): 20m W6WX(2), 17m VE8AT(1), 15m 4U1UN(0),
        // 12m YV5B(17), 10m OA4B(16).
        table(20, from, &levels, &mut out);
        assert_eq!(out[0].beacon, 2);
        assert_eq!(out[2].beacon, 0);
        assert_eq!(out[3].beacon, 17);
        for i in 0..N_BANDS {
            assert_eq!(out[i].band, i);
            assert_eq!(out[i].level, levels[i]);
            assert_eq!(out[i].beacon, beacon_on(20, BANDS[i]));
        }
        // 15 m is 4U1UN in New York: a few hundred km from Boston.
        assert!((200..=500).contains(&out[2].dist_km), "{}", out[2].dist_km);
        assert!(out[2].bearing_deg < 360);
    }

    #[test]
    fn rank_puts_strongest_first() {
        let from = to_point(b"FN42").unwrap();
        let levels = [5i16, 3, 9, 0, -1];
        let mut out = [Heard {
            band: 0,
            beacon: 0,
            level: 0,
            dist_km: 0,
            bearing_deg: 0,
        }; N_BANDS];
        table(20, from, &levels, &mut out);
        rank_by_level(&mut out);
        assert_eq!(out[0].level, 9);
        assert_eq!(out[1].level, 5);
        assert_eq!(out[4].level, -1);
        // The strongest row kept its band (15 m, index 2) and beacon.
        assert_eq!(out[0].band, 2);
        assert_eq!(out[0].beacon, beacon_on(20, BANDS[2]));
    }
}
