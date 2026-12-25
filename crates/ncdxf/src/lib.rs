//! NCDXF/IARU International Beacon Project schedule for ShackBox.
//!
//! Eighteen beacons share five HF bands (20, 17, 15, 12 and 10 m), each
//! transmitting its callsign and four power-step dashes for ten seconds a
//! band on a 180-second cycle aligned to the UTC hour. This crate says
//! which beacon is on each band at a given UTC time, the great-circle
//! distance and bearing to each from a Maidenhead grid, and builds a
//! "which did I hear" table from the operator's per-band levels.
//!
//! `no_std`, no allocation. Receive only: it reads the clock and does
//! geometry; it never transmits and never touches the network. From the
//! published NCDXF/IARU timetable (see docs/PROVENANCE.md), not from any
//! program's code.

#![no_std]

pub mod geo;
pub mod heard;
pub mod schedule;

pub use geo::{bearing_deg, distance_km, to_point, Point};
pub use heard::{rank_by_level, table as heard_table, Heard};
pub use schedule::{
    beacon_on, on_now, secs_into_slot, slot_at, Band, Beacon, BANDS, BEACONS, CYCLE_SECS, N_BANDS,
    N_BEACONS, SLOT_SECS,
};

/// Distance (km) and initial bearing (degrees) from `from` to beacon
/// `index`, or `None` if `index` is out of range.
pub fn range_bearing(from: Point, index: usize) -> Option<(u32, u16)> {
    let b = BEACONS.get(index)?;
    Some((distance_km(from, b.point), bearing_deg(from, b.point)))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn range_bearing_to_a_beacon() {
        let from = to_point(b"FN42").unwrap();
        // Beacon 0 is 4U1UN in New York, a few hundred km south-west.
        let (d, brg) = range_bearing(from, 0).unwrap();
        assert!((200..=500).contains(&d), "dist {d}");
        assert!((200..=260).contains(&brg), "bearing {brg}");
        assert!(range_bearing(from, N_BEACONS).is_none());
    }

    #[test]
    fn re_exports_present() {
        assert_eq!(N_BEACONS, 18);
        assert_eq!(N_BANDS, 5);
        assert_eq!(CYCLE_SECS, 180);
        assert_eq!(SLOT_SECS, 10);
        assert_eq!(BANDS.len(), N_BANDS);
        assert_eq!(BEACONS.len(), N_BEACONS);
    }
}
