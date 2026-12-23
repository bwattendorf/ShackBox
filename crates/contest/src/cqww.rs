//! CQ World Wide DX Contest (CW and SSB).
//!
//! From the CQ WW DX Contest rules, https://cqww.com/rules.htm, read
//! 2026-12-22; see docs/PROVENANCE.md. Cabrillo names CQ-WW-CW and
//! CQ-WW-SSB from the Cabrillo contest-name list (cqww.com/cabrillo.htm).
//!
//! - Six bands: 160, 80, 40, 20, 15, 10 m. Each station once per band.
//! - Exchange: a signal report and the station's CQ zone (RST + zone on CW,
//!   RS + zone on phone).
//! - Points, by where the two stations are:
//!   - different continents: 3;
//!   - same continent, different countries: 1, except different countries
//!     both inside North America: 2;
//!   - same country: 0 (still counts for multipliers).
//! - Multipliers, each counted once per band: CQ zones worked and countries
//!   (DXCC/WAE entities) worked. The score is total points times the sum of
//!   zone and country multipliers.
//!
//! The point value and the country multiplier need each station's country
//! and continent. A CQ zone is in the exchange, but the country and
//! continent come from the call sign, which ShackBox has no table for: so
//! the log's rules ([`rules_cw`]/[`rules_ssb`]) validate the exchange and
//! find dupes but carry no points or multiplier, and [`qso_points`], the
//! multiplier counting and [`score`] here work from country and continent
//! the caller supplies (see docs/cloud/contest-more.md).

use crate::{count_distinct_per_band, Kind, Points, Rules, Scope};

/// Continent of a station, for the point rule.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Continent {
    NorthAmerica,
    SouthAmerica,
    Europe,
    Africa,
    Asia,
    Oceania,
    Antarctica,
}

/// Points for one contact between a station in `mine` and one in `theirs`;
/// `same_country` is true when both are the same DXCC/WAE country.
///
/// Same country 0, same continent 1 (2 if both in North America), different
/// continents 3.
pub fn qso_points(mine: Continent, theirs: Continent, same_country: bool) -> u32 {
    if same_country {
        0
    } else if mine == theirs {
        if mine == Continent::NorthAmerica {
            2
        } else {
            1
        }
    } else {
        3
    }
}

/// The log's rules under Cabrillo name `contest`: exchange RST + CQ zone,
/// each station once per band, no in-log points or multiplier (see the
/// module note and [`qso_points`]/[`score`]).
pub fn rules(contest: &str) -> Rules {
    Rules::fixed(
        contest,
        &[Kind::Rst, Kind::Zone],
        Scope::PerBand,
        Points {
            cw: 0,
            phone: 0,
            data: 0,
        },
        None,
    )
}

/// CW (Cabrillo `CQ-WW-CW`).
pub fn rules_cw() -> Rules {
    rules("CQ-WW-CW")
}

/// Phone (Cabrillo `CQ-WW-SSB`).
pub fn rules_ssb() -> Rules {
    rules("CQ-WW-SSB")
}

/// Distinct CQ zones worked, once per band. `items` is one `(band, zone)`
/// per counted contact, the zone taken from the exchange.
pub fn zone_mult(items: &[(&[u8], &[u8])]) -> u32 {
    count_distinct_per_band(items)
}

/// Distinct countries worked, once per band. `items` is one
/// `(band, country)` per counted contact, the country label supplied by the
/// caller (from a prefix lookup ShackBox does not ship).
pub fn country_mult(items: &[(&[u8], &[u8])]) -> u32 {
    count_distinct_per_band(items)
}

/// The claimed score: total QSO points times the sum of the zone and
/// country multipliers.
pub fn score(qso_points: u32, zones: u32, countries: u32) -> u32 {
    qso_points.saturating_mul(zones.saturating_add(countries))
}
