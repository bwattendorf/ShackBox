//! Amateur band names from a frequency, for the page's labels and colours.
//!
//! Edges are the widest of the ITU Region 1-3 allocations (Radio
//! Regulations Article 5) and the US plan (47 CFR 97.301), so a frequency
//! inside any region's band gets its name; this is for labels, never for
//! deciding where a station may transmit.

/// (low kHz, high kHz inclusive, name)
const BANDS: [(u32, u32, &str); 17] = [
    (135, 138, "2200m"),
    (472, 479, "630m"),
    (1_800, 2_000, "160m"),
    (3_500, 4_000, "80m"),
    (5_250, 5_450, "60m"),
    (7_000, 7_300, "40m"),
    (10_100, 10_150, "30m"),
    (14_000, 14_350, "20m"),
    (18_068, 18_168, "17m"),
    (21_000, 21_450, "15m"),
    (24_890, 24_990, "12m"),
    (28_000, 29_700, "10m"),
    (50_000, 54_000, "6m"),
    (70_000, 71_000, "4m"),
    (144_000, 148_000, "2m"),
    (219_000, 225_000, "1.25m"),
    (420_000, 450_000, "70cm"),
];

/// The band of a frequency in kHz, or `None` outside them.
pub fn of_khz(khz: u32) -> Option<&'static str> {
    BANDS
        .iter()
        .find(|(lo, hi, _)| (*lo..=*hi).contains(&khz))
        .map(|b| b.2)
}

/// The band of a frequency in Hz.
pub fn of_hz(hz: u32) -> Option<&'static str> {
    of_khz(hz / 1000)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn common_dial_frequencies() {
        assert_eq!(of_hz(14_074_000), Some("20m"));
        assert_eq!(of_hz(7_074_000), Some("40m"));
        assert_eq!(of_hz(3_573_000), Some("80m"));
        assert_eq!(of_hz(144_390_000), Some("2m"));
        assert_eq!(of_hz(144_489_000), Some("2m"));
        assert_eq!(of_hz(28_074_000), Some("10m"));
        assert_eq!(of_hz(50_313_000), Some("6m"));
        assert_eq!(of_hz(10_138_700), Some("30m"));
        assert_eq!(of_hz(5_357_000), Some("60m"));
        assert_eq!(of_hz(474_200), Some("630m"));
        assert_eq!(of_hz(446_000_000), Some("70cm"));
    }

    #[test]
    fn outside_the_bands() {
        assert_eq!(of_hz(10_000_000), None);
        assert_eq!(of_hz(162_550_000), None);
        assert_eq!(of_hz(131_550_000), None);
        assert_eq!(of_hz(0), None);
        assert_eq!(of_hz(u32::MAX), None);
    }

    #[test]
    fn the_table_is_sorted_and_does_not_overlap() {
        for w in BANDS.windows(2) {
            assert!(w[0].0 <= w[0].1 && w[0].1 < w[1].0, "{:?}", w);
        }
    }
}
