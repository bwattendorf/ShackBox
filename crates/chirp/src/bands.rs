//! Where an imported channel may transmit: the firmware's own transmit
//! table for the radio's region (a copy of `tx_guard_bands` and
//! `tx_guard_bands_jp` in firmware/src/drivers/tx_guard.c, which a test
//! keeps equal), and, on top, the stock IC-705 plan of the radio's
//! destination when the caller knows it (`civ::bandplan`).
//!
//! This only marks channels; tx_guard decides again at every key-up, with
//! the whole emission's width. An import never widens anything.

use civ::bandplan::Plan;

/// One range, both edges inside (Hz).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Band {
    pub lo: u32,
    pub hi: u32,
}

const fn b(lo: u32, hi: u32) -> Band {
    Band { lo, hi }
}

/// The US table (`tx_guard_bands`, with TX_GUARD_70CM_FROM_420 0, its
/// default): 160 m to 70 cm, no 60 m, no 4 m.
pub const US: [Band; 12] = [
    b(1_800_000, 2_000_000),
    b(3_500_000, 4_000_000),
    b(7_000_000, 7_300_000),
    b(10_100_000, 10_150_000),
    b(14_000_000, 14_350_000),
    b(18_068_000, 18_168_000),
    b(21_000_000, 21_450_000),
    b(24_890_000, 24_990_000),
    b(28_000_000, 29_700_000),
    b(50_000_000, 54_000_000),
    b(144_000_000, 148_000_000),
    b(430_000_000, 450_000_000),
];

/// Japan's table (`tx_guard_bands_jp`).
pub const JP: [Band; 18] = [
    b(1_800_000, 1_875_000),
    b(1_907_500, 1_912_500),
    b(3_500_000, 3_580_000),
    b(3_599_000, 3_612_000),
    b(3_662_000, 3_687_000),
    b(3_702_000, 3_716_000),
    b(3_745_000, 3_770_000),
    b(3_791_000, 3_805_000),
    b(7_000_000, 7_200_000),
    b(10_100_000, 10_150_000),
    b(14_000_000, 14_350_000),
    b(18_068_000, 18_168_000),
    b(21_000_000, 21_450_000),
    b(24_890_000, 24_990_000),
    b(28_000_000, 29_700_000),
    b(50_000_000, 54_000_000),
    b(144_000_000, 146_000_000),
    b(430_000_000, 440_000_000),
];

/// The radio's region, as tx_guard knows it (TXG_REGION_US / _JP).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Region {
    Us,
    Jp,
}

impl Region {
    pub fn table(self) -> &'static [Band] {
        match self {
            Region::Us => &US,
            Region::Jp => &JP,
        }
    }
}

/// The transmit check an import uses.
#[derive(Clone, Copy, Debug)]
pub struct Bands {
    pub region: Region,
    /// The radio's stock plan (0..=4), when known: a channel must also lie
    /// inside it (an E radio for Europe or the UK gets narrower bands).
    pub plan: Option<&'static Plan>,
}

impl Bands {
    pub const fn new(region: Region) -> Self {
        Bands { region, plan: None }
    }

    /// With stock plan `number` on top; `None` if there is no such plan.
    pub fn with_plan(region: Region, number: u8) -> Option<Self> {
        civ::bandplan::plan(number).map(|p| Bands {
            region,
            plan: Some(p),
        })
    }

    /// May a carrier at `hz` be marked transmit-capable?
    pub fn allows(&self, hz: u32) -> bool {
        self.region.table().iter().any(|r| r.lo <= hz && hz <= r.hi)
            && self.plan.is_none_or(|p| p.allows(hz, hz))
    }
}

/// What the stock IC-705 receives (30 kHz to 199.999999 MHz, 400 to
/// 470 MHz): the default receive coverage when the caller gives none.
pub fn stock_coverage(hz: u32) -> bool {
    (30_000..=199_999_999).contains(&hz) || (400_000_000..=470_000_000).contains(&hz)
}
