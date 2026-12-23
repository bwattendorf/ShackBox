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
            THIRTY,
            TWENTY,
            SEVENTEEN,
            FIFTEEN,
            TWELVE,
            TEN,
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
            THIRTY,
            TWENTY,
            SEVENTEEN,
            FIFTEEN,
            TWELVE,
            TEN,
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
            THIRTY,
            TWENTY,
            SEVENTEEN,
            FIFTEEN,
            TWELVE,
            TEN,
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
            THIRTY,
            TWENTY,
            SEVENTEEN,
            FIFTEEN,
            TWELVE,
            TEN,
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
            THIRTY,
            TWENTY,
            SEVENTEEN,
            FIFTEEN,
            TWELVE,
            TEN,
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

// -- destination code to stock plan (the HIGH fix of 2026-12-20).
//
// The IC-705's destination (the factory "version", stored in the diode
// matrix on the main unit and copied into the EEPROM; the firmware reads
// both in radio_region.c) chooses which of the five plans above the stock
// radio enforces. FREQUENCY_RANGES.md names only two of the numbers
// verbatim: #12 USA (plan 1) and #13 Europe (plan 0). It gives NO number
// for the UK (plan 2/3) or restrictive (plan 4) plans, and NO number for
// Japanese radios (which have no stock plan in the source at all; the
// firmware gives a J radio Japan's own table, radio_region.c, and this
// mapping is for E radios only). So this maps the two confirmed
// destinations and sends every other destination to the narrowest plan.
//
// The byte code a radio actually reports (sub-CPU 0x00..0x02 and EEPROM
// 0x3FC81..0x3FC84) is mapped to a destination/plan in the firmware's own
// table (radio_region_codes[]); only the US development radio's bytes have
// been seen (f1 4f 70). The number-to-plan mapping here is the published
// side of that; the byte-to-number side stays UNKNOWN until a European or
// UK radio is read (docs/cloud/region-plans.md).

/// Icom destination number of a USA IC-705 (FREQUENCY_RANGES.md #12).
pub const DEST_USA: u8 = 12;
/// Icom destination number of a European IC-705 (FREQUENCY_RANGES.md #13).
pub const DEST_EUROPE: u8 = 13;

/// The narrowest plan: the intersection of all five stock plans, so a span
/// it allows is allowed by every stock plan. Used for any destination not
/// confirmed by the source, so an unknown radio can never be let transmit
/// where its real stock plan would refuse. This is NOT a stock plan the
/// radio carries (its `number` is a sentinel, not 0..=4), and it is not in
/// [`PLANS`]; the `narrowest_is_the_intersection_of_all_plans` test checks
/// it against the live intersection of the five plans so it cannot drift.
///
/// 60 m is absent (plan 4 has none) and 4 m is absent (only plans 2 and 3
/// have it); 160/80/40/6/2 m and 70 cm are each the tightest common piece.
pub const PLAN_NARROWEST: Plan = Plan {
    number: 255,
    region: "narrowest (intersection of all stock plans; unknown destination)",
    ranges: &[
        r(1_810_000, 1_825_000, "160 m"),
        r(3_500_000, 3_540_000, "80 m"),
        r(7_000_000, 7_100_000, "40 m"),
        THIRTY,
        TWENTY,
        SEVENTEEN,
        FIFTEEN,
        TWELVE,
        TEN,
        r(50_000_000, 52_000_000, "6 m"),
        r(144_000_000, 146_000_000, "2 m"),
        r(430_000_000, 440_000_000, "70 cm"),
    ],
};

/// The stock transmit plan for an E radio's Icom destination number.
///
/// `DEST_USA` (#12) gives plan 1 and `DEST_EUROPE` (#13) gives plan 0, the
/// only two the source names; every other number gives [`PLAN_NARROWEST`],
/// the intersection of all plans, so an unrecognised destination is held to
/// what every plan allows. Japanese radios are not E radios and are handled
/// by the firmware before this is reached.
pub fn plan_for_destination(dest: u8) -> &'static Plan {
    match dest {
        DEST_USA => plan(1),
        DEST_EUROPE => plan(0),
        _ => None,
    }
    .unwrap_or(&PLAN_NARROWEST)
}

// -- the effective transmit table (stock plan AND the legal table).
//
// ShackBox's own transmit tables (the firmware's tx_guard, one per region)
// are the amateur-band legal limits it chooses to enforce. The radio's
// stock plan is a second, independent limit the hardware enforces. A
// transmit is allowed only where BOTH allow it, so the effective table is
// their intersection; it can only be narrower than either. Nothing here
// widens anything: `intersect` and `effective_allows` can only remove
// frequencies, never add them.

/// Does `ranges` (each `lo <= hi`) hold the whole span `lo..=hi` inside one
/// range? `ranges` need not be sorted.
pub fn ranges_allow(ranges: &[Range], lo: u32, hi: u32) -> bool {
    lo <= hi && ranges.iter().any(|r| r.lo <= lo && hi <= r.hi)
}

/// Would a radio of this stock `plan`, running ShackBox's `legal` table for
/// its region, be allowed to transmit the whole span `lo..=hi`? True only
/// when both the plan and the legal table hold the span: the final
/// permission is the intersection of the two.
pub fn effective_allows(plan: &Plan, legal: &[Range], lo: u32, hi: u32) -> bool {
    plan.allows(lo, hi) && ranges_allow(legal, lo, hi)
}

/// Write the intersection of `a` and `b` into `out`, returning how many
/// ranges it has. Both inputs must be sorted by `lo` and non-overlapping
/// (as the plans and the firmware tables are); the output is then sorted
/// and non-overlapping too. Ranges past `out.len()` are counted but not
/// written, so a caller can size `out` to at least `a.len() + b.len()` (a
/// safe upper bound) or check the returned count against `out.len()`. Each
/// written range takes its name from `a`.
pub fn intersect(a: &[Range], b: &[Range], out: &mut [Range]) -> usize {
    let (mut i, mut j, mut n) = (0usize, 0usize, 0usize);
    while let (Some(ra), Some(rb)) = (a.get(i), b.get(j)) {
        let lo = ra.lo.max(rb.lo);
        let hi = ra.hi.min(rb.hi);
        if lo <= hi {
            if let Some(slot) = out.get_mut(n) {
                *slot = Range {
                    lo,
                    hi,
                    name: ra.name,
                };
            }
            n += 1;
        }
        // Advance the range that ends first; on a tie advance both by
        // stepping the one in `a`, then `b` catches up next loop.
        if ra.hi <= rb.hi {
            i += 1;
        } else {
            j += 1;
        }
    }
    n
}
