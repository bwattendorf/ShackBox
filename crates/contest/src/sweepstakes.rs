//! ARRL November Sweepstakes.
//!
//! From the ARRL November Sweepstakes rules, http://www.arrl.org/sweepstakes
//! and the full rules PDF contests.arrl.org/ContestRules/SS-Rules.pdf, read
//! 2026-12-22; see docs/PROVENANCE.md. The Cabrillo names ARRL-SS-CW and
//! ARRL-SS-SSB are from the Cabrillo contest-name list (see docs/PROVENANCE.md).
//!
//! - Exchange, in order: a consecutive serial number; a precedence letter
//!   (Q QRP, A low power, B high power, U unlimited, M multi-op, S school
//!   club); the station's own call sign; the check (last two digits of the
//!   year first licensed); the ARRL/RAC section.
//! - Each station is worked only once, regardless of band (CW and phone are
//!   separate contests).
//! - Two points per contact.
//! - Multiplier: each ARRL/RAC section worked once (the section is the last
//!   field of the exchange). The score is points times sections.
//!
//! The call sign appears in the on-air exchange, so store the received
//! exchange as "SERIAL PREC CALL CHECK SECTION"; the Cabrillo QSO line then
//! reads as Sweepstakes wants it.

use crate::{Kind, Points, Rules, Scope};

/// Points per contact (the same for every mode).
pub const POINTS: Points = Points {
    cw: 2,
    phone: 2,
    data: 2,
};

/// The exchange fields, in order: serial, precedence, call, check, section.
pub const EXCHANGE: [Kind; 5] = [
    Kind::Serial,
    Kind::Precedence,
    Kind::Call,
    Kind::Check,
    Kind::Section,
];

/// Sweepstakes rules under the Cabrillo name `contest` (use [`rules_cw`] or
/// [`rules_ssb`] for the standard names).
pub fn rules(contest: &str) -> Rules {
    // Index 4 (the section) is the multiplier, counted once for the contest.
    Rules::fixed(
        contest,
        &EXCHANGE,
        Scope::Once,
        POINTS,
        Some((4, Scope::Once)),
    )
}

/// CW Sweepstakes (Cabrillo `ARRL-SS-CW`).
pub fn rules_cw() -> Rules {
    rules("ARRL-SS-CW")
}

/// Phone Sweepstakes (Cabrillo `ARRL-SS-SSB`).
pub fn rules_ssb() -> Rules {
    rules("ARRL-SS-SSB")
}
