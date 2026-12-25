//! Where a transmission could be legal and possible on an IC-7110, and with
//! how much power, by region.
//!
//! **Design only.** Behind the `ic7110` feature, which no radio build turns on, and
//! nothing here keys anything: a yes from [`check`] is not permission. On a
//! radio, tx_guard stays in front of every key-up, with Transmit OFF at every
//! start and a bench lock per source.
//!
//! Two tables meet: what the law allows ([`legal`]) and what the radio's
//! version transmits on ([`coverage`], Icom's Basic manual p. 88). The
//! IC-705's tables have no power in them because 10 W is under every limit
//! they meet. At 100 W that is no longer so, so these do.
//!
//! A programmer's reading, not legal advice. Sources and read dates are in
//! docs/PROVENANCE.md. Not modelled: licence classes in the US, emissions
//! allowed per segment, field-strength limits at borders, the UK's 0.5 W EIRP
//! limit in an aircraft.

/// One segment, both edges inside (Hz).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Seg {
    pub lo: u32,
    pub hi: u32,
    pub legal: Power,
}

/// What the rules say about power.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Power {
    /// Watts PEP out of the transmitter.
    Pep(u16),
    /// Watts ERP: it depends on the antenna, so a power setting alone
    /// cannot show that it is kept.
    Erp(u16),
    /// Set by each country or by the station's own licence.
    National,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Region {
    Us,
    Uk(UkClass),
    /// What all CEPT countries have in common.
    Eu,
    Japan,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum UkClass {
    /// Not known: treated as the lowest.
    Unknown,
    Foundation,
    Intermediate,
    Full,
}

/// Why not.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum No {
    /// Not wholly inside a segment of the region's rules.
    Law,
    /// Not wholly inside what this version of the radio transmits on.
    Radio,
    /// Icom has not published what this version transmits on.
    CoverageUnknown,
    /// The lower edge is above the upper one.
    Backwards,
}

/// A place that both tables allow.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Yes {
    /// The most this radio makes there, watts PEP (AM: a quarter of it).
    pub radio_w: u16,
    /// The strictest rule over the whole emission.
    pub legal: Power,
}

impl Yes {
    /// The highest power that is certain to be allowed, whatever the antenna
    /// and the country. `None`: nobody can say without asking the operator,
    /// so there is no power to use until they have entered their limit.
    pub fn cap_w(&self) -> Option<u16> {
        match self.legal {
            Power::Pep(w) => Some(w.min(self.radio_w)),
            Power::Erp(_) | Power::National => None,
        }
    }
}

/// Receive ranges (Icom's Basic manual p. 88), whole Hz.
pub fn receives(hz: u64) -> bool {
    (30_000..=199_999_999).contains(&hz) || (400_000_000..=470_000_000).contains(&hz)
}

const fn s(lo: u32, hi: u32, legal: Power) -> Seg {
    Seg { lo, hi, legal }
}
const fn pep(lo: u32, hi: u32, w: u16) -> Seg {
    s(lo, hi, Power::Pep(w))
}
const fn nat(lo: u32, hi: u32) -> Seg {
    s(lo, hi, Power::National)
}

/// 47 CFR 97.301(a)-(d), 97.303, 97.313. All licence classes together. 60 m
/// is left out: its limits are ERP on channels 2.8 kHz wide.
const US: &[Seg] = &[
    pep(1_800_000, 2_000_000, 1500),
    pep(3_500_000, 4_000_000, 1500),
    pep(7_000_000, 7_300_000, 1500),
    pep(10_100_000, 10_150_000, 200),
    pep(14_000_000, 14_350_000, 1500),
    pep(18_068_000, 18_168_000, 1500),
    pep(21_000_000, 21_450_000, 1500),
    pep(24_890_000, 24_990_000, 1500),
    pep(28_000_000, 29_700_000, 1500),
    pep(50_000_000, 54_000_000, 1500),
    pep(144_000_000, 148_000_000, 1500),
    // from 430 as the firmware's table (Line A); 50 W near some military
    // areas (97.313(f)), which is also all this radio makes here
    pep(430_000_000, 450_000_000, 50),
];

/// UK licence terms by class. 60 m left out (channels, EIRP); 431-432 MHz
/// left out (not near London, and where the radio is, is not known).
macro_rules! uk {
    ($normal:expr, $m160:expr, $m30:expr, $six:expr, $four:expr, $cm70:expr, $erp:expr) => {
        &[
            pep(1_810_000, 1_849_999, $normal),
            pep(1_850_000, 2_000_000, $m160),
            pep(3_500_000, 3_800_000, $normal),
            pep(7_000_000, 7_200_000, $normal),
            pep(10_100_000, 10_150_000, $m30),
            pep(14_000_000, 14_350_000, $normal),
            pep(18_068_000, 18_168_000, $normal),
            pep(21_000_000, 21_450_000, $normal),
            pep(24_890_000, 24_990_000, $normal),
            pep(28_000_000, 29_700_000, $normal),
            pep(50_000_000, 50_999_999, $normal),
            pep(51_000_000, 52_000_000, $six),
            pep(70_000_000, 70_500_000, $four),
            pep(144_000_000, 146_000_000, $normal),
            s(430_000_000, 431_000_000, Power::Erp($erp)),
            pep(432_000_000, 440_000_000, $cm70),
        ]
    };
}
const UK_FOUNDATION: &[Seg] = uk!(25, 25, 25, 25, 25, 25, 25);
const UK_INTERMEDIATE: &[Seg] = uk!(100, 32, 100, 100, 100, 100, 40);
const UK_FULL: &[Seg] = uk!(1000, 32, 400, 100, 160, 400, 40);

/// The European Common Allocation table (ERC Report 25). Power is national.
const EU: &[Seg] = &[
    nat(1_810_000, 1_850_000),
    nat(3_500_000, 3_800_000),
    nat(7_000_000, 7_200_000),
    nat(10_100_000, 10_150_000),
    nat(14_000_000, 14_350_000),
    nat(18_068_000, 18_168_000),
    nat(21_000_000, 21_450_000),
    nat(24_890_000, 24_990_000),
    nat(28_000_000, 29_700_000),
    nat(50_000_000, 52_000_000),
    nat(144_000_000, 146_000_000),
    nat(430_000_000, 440_000_000),
];

/// Japan's use classification, the same edges as the firmware's own table.
/// The power is on the station's licence.
const JAPAN: &[Seg] = &[
    nat(1_800_000, 1_875_000),
    nat(1_907_500, 1_912_500),
    nat(3_500_000, 3_580_000),
    nat(3_599_000, 3_612_000),
    nat(3_662_000, 3_687_000),
    nat(3_702_000, 3_716_000),
    nat(3_745_000, 3_770_000),
    nat(3_791_000, 3_805_000),
    nat(7_000_000, 7_200_000),
    nat(10_100_000, 10_150_000),
    nat(14_000_000, 14_350_000),
    nat(18_068_000, 18_168_000),
    nat(21_000_000, 21_450_000),
    nat(24_890_000, 24_990_000),
    nat(28_000_000, 29_700_000),
    nat(50_000_000, 54_000_000),
    nat(144_000_000, 146_000_000),
    nat(430_000_000, 440_000_000),
];

/// The region's segments, in rising order.
pub fn legal(r: Region) -> &'static [Seg] {
    match r {
        Region::Us => US,
        Region::Uk(UkClass::Unknown | UkClass::Foundation) => UK_FOUNDATION,
        Region::Uk(UkClass::Intermediate) => UK_INTERMEDIATE,
        Region::Uk(UkClass::Full) => UK_FULL,
        Region::Eu => EU,
        Region::Japan => JAPAN,
    }
}

/// The US version (both edges inside). Icom prints 1.999999 and 3.999999.
const COVER_US: &[(u32, u32)] = &[
    (1_800_000, 1_999_999),
    (3_500_000, 3_999_999),
    (5_255_000, 5_405_000),
    (7_000_000, 7_300_000),
    (10_100_000, 10_150_000),
    (14_000_000, 14_350_000),
    (18_068_000, 18_168_000),
    (21_000_000, 21_450_000),
    (24_890_000, 24_990_000),
    (28_000_000, 29_700_000),
    (50_000_000, 54_000_000),
    (144_000_000, 148_000_000),
    (430_000_000, 450_000_000),
];

/// The European version.
const COVER_EUR: &[(u32, u32)] = &[
    (1_810_000, 1_999_999),
    (3_500_000, 3_800_000),
    (5_255_000, 5_405_000),
    (7_000_000, 7_200_000),
    (10_100_000, 10_150_000),
    (14_000_000, 14_350_000),
    (18_068_000, 18_168_000),
    (21_000_000, 21_450_000),
    (24_890_000, 24_990_000),
    (28_000_000, 29_700_000),
    (50_000_000, 52_000_000),
    (70_000_000, 70_500_000),
    (144_000_000, 146_000_000),
    (430_000_000, 440_000_000),
];

/// What the radio sold in this region transmits on. `None`: not public.
pub fn coverage(r: Region) -> Option<&'static [(u32, u32)]> {
    match r {
        Region::Us => Some(COVER_US),
        Region::Uk(_) | Region::Eu => Some(COVER_EUR),
        Region::Japan => None,
    }
}

/// The radio's highest power: 100 W up to 6 m, 50 W from 70 MHz up.
fn radio_w(hz: u32) -> u16 {
    if hz <= 54_000_000 {
        100
    } else {
        50
    }
}

/// The stricter of two. A rule the operator has to settle outranks a number,
/// and ERP outranks a national limit only so that it is not lost.
fn stricter(a: Power, b: Power) -> Power {
    match (a, b) {
        (Power::Pep(x), Power::Pep(y)) => Power::Pep(x.min(y)),
        (Power::Erp(x), Power::Erp(y)) => Power::Erp(x.min(y)),
        (Power::Erp(x), _) | (_, Power::Erp(x)) => Power::Erp(x),
        _ => Power::National,
    }
}

/// The strictest rule over `lo..=hi`, when touching segments cover all of it.
fn over(table: &[Seg], lo: u32, hi: u32) -> Option<Power> {
    let mut at = lo;
    let mut power: Option<Power> = None;
    for seg in table {
        if !(seg.lo..=seg.hi).contains(&at) {
            continue;
        }
        power = Some(power.map_or(seg.legal, |p| stricter(p, seg.legal)));
        if hi <= seg.hi {
            return power;
        }
        at = seg.hi.saturating_add(1);
    }
    None
}

/// The whole emission, from its lowest to its highest frequency (Hz, not the
/// dial: USB on 14.349 MHz reaches past the band edge).
pub fn check(r: Region, lo: u32, hi: u32) -> Result<Yes, No> {
    if lo > hi {
        return Err(No::Backwards);
    }
    let legal = over(legal(r), lo, hi).ok_or(No::Law)?;
    let cover = coverage(r).ok_or(No::CoverageUnknown)?;
    if !cover.iter().any(|&(a, b)| a <= lo && hi <= b) {
        return Err(No::Radio);
    }
    Ok(Yes {
        radio_w: radio_w(hi),
        legal,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    /// No region has the stricter side below the looser one today; the next
    /// change of a rule may.
    #[test]
    fn the_strictest_side_wins_from_either_end() {
        let n = Power::National;
        let table = [
            pep(10, 19, 5),
            pep(20, 29, 100),
            s(30, 39, Power::Erp(40)),
            s(40, 49, n),
        ];
        assert_eq!(over(&table, 15, 25), Some(Power::Pep(5)));
        assert_eq!(over(&table, 25, 35), Some(Power::Erp(40)));
        assert_eq!(over(&table, 35, 45), Some(Power::Erp(40)));
        assert_eq!(over(&table, 20, 49), Some(Power::Erp(40)));
        assert_eq!(over(&table[..2], 10, 30), None);
        assert_eq!(stricter(Power::Pep(5), n), n);
        assert_eq!(stricter(n, Power::Pep(5)), n);
    }
}
