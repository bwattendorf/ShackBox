//! ARRL International DX Contest, both the W/VE side and the DX side.
//!
//! From the ARRL International DX Contest rules, http://www.arrl.org/arrl-dx
//! and the full rules PDF contests.arrl.org/ContestRules/DX-Rules.pdf, read
//! 2026-12-22; see docs/PROVENANCE.md. Cabrillo names ARRL-DX-CW and
//! ARRL-DX-SSB from the Cabrillo contest-name list.
//!
//! - W and VE stations work DX stations and the other way round; a station
//!   never works its own side.
//! - W/VE stations send a signal report and their state or province; DX
//!   stations send a signal report and their transmitter power.
//! - Three points per contact.
//! - Each station once per band (160, 80, 40, 20, 15, 10 m; CW and phone are
//!   separate contests).
//! - Multipliers, counted once per band:
//!   - a W/VE entrant counts DXCC entities worked (not the USA or Canada);
//!   - a DX entrant counts the 48 contiguous US states, DC, and Canadian
//!     provinces and territories (the state or province in the exchange).
//!
//! The W/VE entrant's multiplier is the worked station's DXCC entity, which
//! a call sign alone does not give; ShackBox ships no DXCC prefix table, so
//! [`rules_wve_cw`]/[`rules_wve_ssb`] carry no in-log multiplier and the
//! entity must be supplied from outside and counted with [`dxcc_mult`] (see
//! docs/cloud/contest-more.md). The DX entrant's multiplier is the state or
//! province in the exchange, so [`rules_dx_cw`]/[`rules_dx_ssb`] score it in
//! the log.

use crate::{count_distinct_per_band, Kind, Points, Rules, Scope};

/// Points per contact (every mode, both sides).
pub const POINTS: Points = Points {
    cw: 3,
    phone: 3,
    data: 3,
};

/// The W/VE side: works DX, receives a report and the DX station's power.
/// No in-log multiplier (DXCC entities are counted with [`dxcc_mult`]).
pub fn rules_wve(contest: &str) -> Rules {
    Rules::fixed(
        contest,
        &[Kind::Rst, Kind::Power],
        Scope::PerBand,
        POINTS,
        None,
    )
}

/// The DX side: works W/VE, receives a report and a state or province.
/// The state or province (field 1) is the multiplier, once per band.
pub fn rules_dx(contest: &str) -> Rules {
    Rules::fixed(
        contest,
        &[Kind::Rst, Kind::WveLoc],
        Scope::PerBand,
        POINTS,
        Some((1, Scope::PerBand)),
    )
}

/// W/VE entrant, CW (Cabrillo `ARRL-DX-CW`).
pub fn rules_wve_cw() -> Rules {
    rules_wve("ARRL-DX-CW")
}

/// W/VE entrant, phone (Cabrillo `ARRL-DX-SSB`).
pub fn rules_wve_ssb() -> Rules {
    rules_wve("ARRL-DX-SSB")
}

/// DX entrant, CW (Cabrillo `ARRL-DX-CW`).
pub fn rules_dx_cw() -> Rules {
    rules_dx("ARRL-DX-CW")
}

/// DX entrant, phone (Cabrillo `ARRL-DX-SSB`).
pub fn rules_dx_ssb() -> Rules {
    rules_dx("ARRL-DX-SSB")
}

/// The W/VE entrant's multiplier: distinct DXCC entities worked, once per
/// band. `items` is one `(band, entity)` per counted contact, the entity
/// label supplied by the caller (from a DXCC prefix lookup ShackBox does not
/// ship). Empty entities are skipped.
pub fn dxcc_mult(items: &[(&[u8], &[u8])]) -> u32 {
    count_distinct_per_band(items)
}
