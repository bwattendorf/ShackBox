//! A table of common amateur satellites with voice transponders.
//!
//! Facts only, in our own layout, from public pages (docs/PROVENANCE.md):
//!
//! - frequencies, tones, modes and notes: AMSAT's "FM Satellites" page
//!   (<https://www.amsat.org/live-fm-satellites/>, page dated 2026-12-17,
//!   read 2026-12-20) and "Linear Satellites" page
//!   (<https://www.amsat.org/live-linear-satellites-2/>, page dated
//!   2026-02-21, read 2026-12-20);
//! - catalog (NORAD) numbers: the SatNOGS DB satellite list
//!   (<https://db.satnogs.org/>, API read 2026-12-20). SO-131 and SO-132
//!   carry SatNOGS temporary numbers (over 99,000) until they are
//!   catalogued: check them against the element file.
//!
//! **Status changes all the time.** [`TABLE_DATE`] says when this was
//! read; a satellite listed active may be off today, and the firmware
//! should show the date with the list. Satellites the radio cannot work
//! (an uplink or downlink outside the IC-705's ranges) are kept, marked by
//! [`Bird::ic705_ok`] being false.

use crate::uplink::{ic705_can_receive, ic705_can_transmit, PlanError, Planner};

/// When the table was read from its sources (year, month, day).
pub const TABLE_DATE: (u16, u8, u8) = (2026, 12, 20);

/// How the source describes the satellite's state.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Status {
    /// Listed as working.
    Active,
    /// Works only part of the time (sunlight, a schedule, testing,
    /// intermittent).
    Part,
    /// Listed, but the source says it is unreliable or failing.
    Unreliable,
    /// No longer in orbit or no longer working by the catalog source.
    Inactive,
}

/// The transponder kind.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    Fm,
    Linear { inverting: bool },
}

/// One satellite (one transponder mode of it).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Bird {
    /// Short name as AMSAT lists it ("SO-50", "AO-7 B").
    pub name: &'static str,
    /// Catalog number (NORAD).
    pub norad: u32,
    pub kind: Kind,
    /// Uplink: one frequency (lo == hi) for FM, the passband for linear.
    pub up_lo_hz: u64,
    pub up_hi_hz: u64,
    /// Downlink, the same way.
    pub dn_lo_hz: u64,
    pub dn_hi_hz: u64,
    /// CTCSS tone needed on the uplink, tenths of a hertz (0: none).
    pub ctcss_dhz: u16,
    /// A different tone that switches the transponder on first (SO-50's
    /// 74.4 Hz arming tone), 0 if none.
    pub arm_ctcss_dhz: u16,
    pub status: Status,
}

impl Bird {
    /// Whether the IC-705 can transmit on the whole uplink and receive the
    /// whole downlink (the region's band plan may still narrow this).
    pub fn ic705_ok(&self) -> bool {
        ic705_can_transmit(self.up_lo_hz)
            && ic705_can_transmit(self.up_hi_hz)
            && ic705_can_receive(self.dn_lo_hz)
            && ic705_can_receive(self.dn_hi_hz)
    }

    /// A planner for this bird. For a linear bird the point starts at the
    /// middle of the downlink passband. Refused (never clamped) when a
    /// frequency is outside the amateur-satellite bands.
    pub fn planner(&self, step_hz: u32) -> Result<Planner, PlanError> {
        match self.kind {
            Kind::Fm => Planner::fm(self.up_lo_hz, self.dn_lo_hz, self.ctcss_dhz, step_hz),
            Kind::Linear { inverting } => {
                let mid = self.dn_lo_hz + (self.dn_hi_hz - self.dn_lo_hz) / 2;
                Planner::linear(
                    self.up_lo_hz,
                    self.up_hi_hz,
                    self.dn_lo_hz,
                    self.dn_hi_hz,
                    inverting,
                    mid,
                    step_hz,
                )
            }
        }
    }
}

const fn fm(
    name: &'static str,
    norad: u32,
    up: u64,
    dn: u64,
    ctcss_dhz: u16,
    status: Status,
) -> Bird {
    Bird {
        name,
        norad,
        kind: Kind::Fm,
        up_lo_hz: up,
        up_hi_hz: up,
        dn_lo_hz: dn,
        dn_hi_hz: dn,
        ctcss_dhz,
        arm_ctcss_dhz: 0,
        status,
    }
}

const fn lin(
    name: &'static str,
    norad: u32,
    up: (u64, u64),
    dn: (u64, u64),
    inverting: bool,
    status: Status,
) -> Bird {
    Bird {
        name,
        norad,
        kind: Kind::Linear { inverting },
        up_lo_hz: up.0,
        up_hi_hz: up.1,
        dn_lo_hz: dn.0,
        dn_hi_hz: dn.1,
        ctcss_dhz: 0,
        arm_ctcss_dhz: 0,
        status,
    }
}

const SO50: Bird = Bird {
    arm_ctcss_dhz: 744,
    ..fm(
        "SO-50",
        27_607,
        145_850_000,
        436_795_000,
        670,
        Status::Active,
    )
};

/// The table. FM birds first, then linear, each as the source lists them.
pub const BIRDS: [Bird; 27] = [
    // FM (AMSAT "FM Satellites", 2026-12-17).
    fm("AO-91", 43_017, 435_250_000, 145_960_000, 0, Status::Part), // avoid in eclipse (battery)
    fm(
        "AO-123",
        61_781,
        145_850_000,
        435_400_000,
        670,
        Status::Active,
    ),
    fm("CAS-3H", 40_908, 144_350_000, 437_200_000, 0, Status::Part), // no set schedule
    fm("IO-86", 40_931, 145_880_000, 435_880_000, 885, Status::Part), // scheduled
    fm("ISS", 25_544, 145_990_000, 437_800_000, 670, Status::Part),  // per ARISS status
    fm(
        "PO-101",
        43_678,
        437_500_000,
        145_900_000,
        1413,
        Status::Unreliable,
    ), // scheduled, appears failing
    fm("RS95S", 67_291, 145_920_000, 436_950_000, 670, Status::Part), // on during testing
    SO50,
    fm("SO-131", 101_101, 145_925_000, 436_888_000, 0, Status::Part), // voice not on Wednesdays
    fm(
        "SO-132",
        101_102,
        29_472_000,
        436_665_000,
        0,
        Status::Active,
    ),
    fm(
        "TEVEL2-1",
        63_217,
        145_970_000,
        436_400_000,
        0,
        Status::Unreliable,
    ),
    fm(
        "TEVEL2-2",
        63_219,
        145_970_000,
        436_400_000,
        0,
        Status::Unreliable,
    ),
    fm(
        "TEVEL2-3",
        63_218,
        145_970_000,
        436_400_000,
        0,
        Status::Unreliable,
    ),
    fm(
        "TEVEL2-4",
        63_213,
        145_970_000,
        436_400_000,
        0,
        Status::Unreliable,
    ),
    fm(
        "TEVEL2-5",
        63_214,
        145_970_000,
        436_400_000,
        0,
        Status::Unreliable,
    ),
    fm(
        "TEVEL2-6",
        63_215,
        145_970_000,
        436_400_000,
        0,
        Status::Unreliable,
    ),
    fm(
        "TEVEL2-7",
        63_238,
        145_970_000,
        436_400_000,
        0,
        Status::Unreliable,
    ),
    fm(
        "TEVEL2-8",
        63_239,
        145_970_000,
        436_400_000,
        0,
        Status::Unreliable,
    ),
    fm(
        "TEVEL2-9",
        63_237,
        145_970_000,
        436_400_000,
        0,
        Status::Unreliable,
    ),
    // Linear (AMSAT "Linear Satellites", 2026-02-21).
    lin(
        "AO-7 A",
        7_530,
        (145_850_000, 145_950_000),
        (29_400_000, 29_500_000),
        false,
        Status::Part,
    ), // sunlight only
    lin(
        "AO-7 B",
        7_530,
        (432_125_000, 432_175_000),
        (145_925_000, 145_975_000),
        true,
        Status::Part,
    ), // uplink outside 435-438
    lin(
        "AO-73",
        39_444,
        (435_130_000, 435_150_000),
        (145_950_000, 145_970_000),
        true,
        Status::Part,
    ), // eclipse only
    lin(
        "FO-29",
        24_278,
        (145_900_000, 146_000_000),
        (435_800_000, 435_900_000),
        true,
        Status::Part,
    ), // scheduled
    lin(
        "JO-97",
        43_803,
        (435_100_000, 435_120_000),
        (145_855_000, 145_875_000),
        true,
        Status::Active,
    ),
    lin(
        "TO-108",
        44_881,
        (435_270_000, 435_290_000),
        (145_915_000, 145_935_000),
        true,
        Status::Part,
    ), // intermittent
    lin(
        "RS-44",
        44_909,
        (145_935_000, 145_995_000),
        (435_610_000, 435_670_000),
        true,
        Status::Active,
    ),
    // SatNOGS DB lists MESAT-1 as re-entered (read 2026-12-20).
    lin(
        "MO-122",
        60_209,
        (145_910_000, 145_940_000),
        (435_810_000, 435_840_000),
        true,
        Status::Inactive,
    ),
];

/// Find a bird by name (as in the table, ASCII case ignored).
pub fn by_name(name: &str) -> Option<&'static Bird> {
    BIRDS.iter().find(|b| b.name.eq_ignore_ascii_case(name))
}

/// The first bird with this catalog number (AO-7 has two modes: A first).
pub fn by_norad(norad: u32) -> Option<&'static Bird> {
    BIRDS.iter().find(|b| b.norad == norad)
}
