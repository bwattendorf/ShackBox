//! The stock IC-705's transmit band plans, one per destination, so
//! ShackBox's own band table (the firmware's tx_guard) can be checked
//! against what a stock radio of each region allows.
//!
//! Facts from sq6emm's FREQUENCY_RANGES.md (MIT; docs/PROVENANCE.md),
//! rebuilt here as edges in Hz: five plans (0..=4) chosen by the
//! destination set at the factory (stored in the radio's configuration).
//! The HF bands from 30 m to 10 m are the same in all five; 60 m
//! (5.255-5.405 MHz) is in every plan but 4. The source gives NO plan for
//! Japanese radios, so none is invented here. This is what stock's
//! hardware plan permits, not what any licence permits.

/// One transmit range, both edges inside (Hz).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Range {
    pub lo: u32,
    pub hi: u32,
    pub name: &'static str,
}

/// One stock plan.
#[derive(Clone, Copy, Debug)]
pub struct Plan {
    pub number: u8,
    /// The destinations the source names for it.
    pub region: &'static str,
    pub ranges: &'static [Range],
}

const fn r(lo: u32, hi: u32, name: &'static str) -> Range {
    Range { lo, hi, name }
}

const SIXTY: Range = r(5_255_000, 5_405_000, "60 m");
const THIRTY: Range = r(10_100_000, 10_150_000, "30 m");
const TWENTY: Range = r(14_000_000, 14_350_000, "20 m");
const SEVENTEEN: Range = r(18_068_000, 18_168_000, "17 m");
const FIFTEEN: Range = r(21_000_000, 21_450_000, "15 m");
const TWELVE: Range = r(24_890_000, 24_990_000, "12 m");
const TEN: Range = r(28_000_000, 29_700_000, "10 m");

/// The five stock plans.
pub const PLANS: &[Plan] = &[
    Plan {
        number: 0,
        region: "Europe (destination 13)",
        ranges: &[
            r(1_800_000, 2_000_000, "160 m"),
            r(3_500_000, 4_000_000, "80 m"),
            SIXTY,
            r(7_000_000, 7_300_000, "40 m"),
            THIRTY, TWENTY, SEVENTEEN, FIFTEEN, TWELVE, TEN,
            r(50_000_000, 54_000_000, "6 m"),
            r(144_000_000, 146_000_000, "2 m"),
            r(430_000_000, 440_000_000, "70 cm"),
        ],
    },
    Plan {
        number: 1,
        region: "USA (destination 12)",
        ranges: &[
            r(1_800_000, 2_000_000, "160 m"),
            r(3_500_000, 4_000_000, "80 m"),
            SIXTY,
            r(7_000_000, 7_300_000, "40 m"),
            THIRTY, TWENTY, SEVENTEEN, FIFTEEN, TWELVE, TEN,
            r(50_000_000, 54_000_000, "6 m"),
            r(144_000_000, 148_000_000, "2 m"),
            r(430_000_000, 450_000_000, "70 cm"),
        ],
    },
    Plan {
        number: 2,
        region: "UK / Europe with 4 m",
        ranges: &[
            r(1_810_000, 2_000_000, "160 m"),
            r(3_500_000, 3_800_000, "80 m"),
            SIXTY,
            r(7_000_000, 7_200_000, "40 m"),
            THIRTY, TWENTY, SEVENTEEN, FIFTEEN, TWELVE, TEN,
            r(50_000_000, 52_000_000, "6 m"),
            r(70_000_000, 70_500_000, "4 m"),
            r(144_000_000, 146_000_000, "2 m"),
            r(430_000_000, 440_000_000, "70 cm"),
        ],
    },
    Plan {
        number: 3,
        region: "UK",
        ranges: &[
            r(1_810_000, 1_850_000, "160 m"),
            r(3_500_000, 3_800_000, "80 m"),
            SIXTY,
            r(7_000_000, 7_200_000, "40 m"),
            THIRTY, TWENTY, SEVENTEEN, FIFTEEN, TWELVE, TEN,
            r(50_000_000, 52_000_000, "6 m"),
            r(70_150_000, 70_250_000, "4 m"),
            r(144_000_000, 146_000_000, "2 m"),
            r(430_000_000, 440_000_000, "70 cm"),
        ],
    },
    Plan {
        number: 4,
        region: "restrictive (Region 1)",
        ranges: &[
            r(1_800_000, 1_825_000, "160 m"),
            r(3_500_000, 3_540_000, "80 m"),
            r(7_000_000, 7_100_000, "40 m"),
            THIRTY, TWENTY, SEVENTEEN, FIFTEEN, TWELVE, TEN,
            r(50_000_000, 54_000_000, "6 m"),
            r(144_000_000, 147_000_000, "2 m"),
            r(430_000_000, 440_000_000, "70 cm"),
        ],
    },
];

/// Plan by number.
pub fn plan(number: u8) -> Option<&'static Plan> {
    PLANS.iter().find(|p| p.number == number)
}

impl Plan {
    /// Would stock transmit everything from `lo` to `hi` Hz under this
    /// plan (the whole span inside one range)?
    pub fn allows(&self, lo: u32, hi: u32) -> bool {
        lo <= hi && self.ranges.iter().any(|r| r.lo <= lo && hi <= r.hi)
    }
}
