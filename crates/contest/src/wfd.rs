//! Winter Field Day (WFDA).
//!
//! From the Winter Field Day rules (2025 edition),
//! https://winterfieldday.org/downloads/2025-rules.pdf, read 2026-12-22; see
//! docs/PROVENANCE.md. Check the year's rules before an event.
//!
//! - Exchange: the station's category (number of transmitters that can key
//!   at once) and class letter, like Field Day's "2M", then the location:
//!   the ARRL/RAC section, "MX" for Mexico, or "DX" elsewhere.
//! - Classes: H (home), I (indoor), O (outdoor), M (mobile).
//! - Each station once per band per mode (phone, CW, digital); up to three
//!   contacts per band, one in each mode.
//! - Points: phone 1, CW 2, digital 2.
//! - The multiplier is the sum of completed objectives (the "objective
//!   multiplier", at most 26); the score is the QSO points times it.
//!
//! The public text gives the score as QSO points times the objective total
//! with no stated floor, so a log that completes no objectives scores zero
//! by that plain reading (see docs/cloud/contest-more.md).

use crate::{Field, Kind, Points, Rules, Scope, MAX_FIELDS};

/// Points per contact: phone 1, CW 2, digital 2 (same as Field Day).
pub const POINTS: Points = Points {
    cw: 2,
    phone: 1,
    data: 2,
};

/// The contest rules for the log (Cabrillo name `WFD`): a class and a
/// location, one contact per band per mode, no in-log multiplier (the
/// multiplier is the objectives; see [`score`]).
pub fn rules() -> Rules {
    let mut exchange = [Kind::Any; MAX_FIELDS];
    exchange[0] = Kind::WfdClass;
    exchange[1] = Kind::Section;
    let mut contest = Field::new();
    contest.set(b"WFD");
    Rules {
        contest,
        exchange,
        fields: 2,
        dupe: Scope::PerBandMode,
        points: POINTS,
        mult: None,
    }
}

/// Station class letter.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Class {
    /// Inside a permanent livable residence.
    Home,
    /// A weather-protected building on a permanent foundation (club, EOC).
    Indoor,
    /// A partly or fully exposed shelter (tent, pavilion, picnic table).
    Outdoor,
    /// A vehicle or vessel (RV, car, boat, mobile EOC).
    Mobile,
}

impl Class {
    pub fn letter(self) -> u8 {
        match self {
            Class::Home => b'H',
            Class::Indoor => b'I',
            Class::Outdoor => b'O',
            Class::Mobile => b'M',
        }
    }
    pub fn from_letter(l: u8) -> Option<Class> {
        Some(match l.to_ascii_uppercase() {
            b'H' => Class::Home,
            b'I' => Class::Indoor,
            b'O' => Class::Outdoor,
            b'M' => Class::Mobile,
            _ => return None,
        })
    }
}

/// A completed objective and the multiplier it is worth. Each kind counts
/// once (claim it again to correct it); the sum is the objective multiplier.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Objective {
    /// 100% alternative power.
    AlternatePower,
    /// Operating more than half a mile from home.
    AwayFromHome,
    /// More than one antenna deployed.
    MultipleAntennas,
    /// An FM satellite contact.
    SatelliteFm,
    /// An SSB or CW satellite contact.
    SatelliteSsbCw,
    /// A Winlink email sent.
    Winlink,
    /// A special event bulletin copied.
    Bulletin,
    /// Contacts made on six different bands.
    SixBands,
    /// More than one mode used.
    MultipleModes,
    /// QRP (5 W or less).
    Qrp,
    /// Six continuous hours of operation.
    SixHours,
}

impl Objective {
    /// 0..=10, one per kind (for the fixed-size "best" table and the C
    /// interface).
    fn kind(self) -> usize {
        match self {
            Objective::AlternatePower => 0,
            Objective::AwayFromHome => 1,
            Objective::MultipleAntennas => 2,
            Objective::SatelliteFm => 3,
            Objective::SatelliteSsbCw => 4,
            Objective::Winlink => 5,
            Objective::Bulletin => 6,
            Objective::SixBands => 7,
            Objective::MultipleModes => 8,
            Objective::Qrp => 9,
            Objective::SixHours => 10,
        }
    }

    /// The kind numbers as the C interface gives them (same order as `kind`).
    pub fn from_kind(kind: u8) -> Option<Objective> {
        Some(match kind {
            0 => Objective::AlternatePower,
            1 => Objective::AwayFromHome,
            2 => Objective::MultipleAntennas,
            3 => Objective::SatelliteFm,
            4 => Objective::SatelliteSsbCw,
            5 => Objective::Winlink,
            6 => Objective::Bulletin,
            7 => Objective::SixBands,
            8 => Objective::MultipleModes,
            9 => Objective::Qrp,
            10 => Objective::SixHours,
            _ => return None,
        })
    }

    /// The multiplier value this objective is worth.
    pub fn value(self) -> u32 {
        match self {
            Objective::AlternatePower => 1,
            Objective::AwayFromHome => 3,
            Objective::MultipleAntennas => 1,
            Objective::SatelliteFm => 2,
            Objective::SatelliteSsbCw => 3,
            Objective::Winlink => 1,
            Objective::Bulletin => 1,
            Objective::SixBands => 6,
            Objective::MultipleModes => 2,
            Objective::Qrp => 4,
            Objective::SixHours => 2,
        }
    }
}

/// How many objective kinds there are.
pub const OBJECTIVE_KINDS: usize = 11;

/// The largest possible objective multiplier (every objective completed).
pub const MAX_OBJECTIVE_MULT: u32 = 26;

/// The objective multiplier for a set of completed objectives: each kind
/// counts once, their values summed (0 to [`MAX_OBJECTIVE_MULT`]).
pub fn objective_mult(done: &[Objective]) -> u32 {
    let mut seen = [false; OBJECTIVE_KINDS];
    for o in done {
        seen[o.kind()] = true;
    }
    let mut total = 0;
    for (i, &s) in seen.iter().enumerate() {
        if s {
            if let Some(o) = Objective::from_kind(i as u8) {
                total += o.value();
            }
        }
    }
    total
}

/// The Winter Field Day score: QSO points times the objective multiplier.
pub fn score(qso_points: u32, objective_mult: u32) -> u32 {
    qso_points.saturating_mul(objective_mult)
}

/// The class as sent in the exchange ("2M"): `transmitters` 1..=99. `None`
/// if out of range or `out` is too small.
pub fn class_text(transmitters: u8, class: Class, out: &mut [u8]) -> Option<usize> {
    if !(1..=99).contains(&transmitters) {
        return None;
    }
    let mut b = [0u8; 3];
    let mut n = 0;
    if transmitters >= 10 {
        b[0] = b'0' + transmitters / 10;
        n = 1;
    }
    b[n] = b'0' + transmitters % 10;
    b[n + 1] = class.letter();
    n += 2;
    out.get_mut(..n)?.copy_from_slice(&b[..n]);
    Some(n)
}
