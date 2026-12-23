//! ARRL Field Day: classes, the power multiplier and bonus points.
//!
//! From the ARRL Field Day rules for 2026 (revised 2026-03-01, "no changes
//! from 2025"), https://www.arrl.org/field-day-rules, read 2026-12-17; see
//! docs/PROVENANCE.md. Check the year's rules before an event: the bonus
//! list changes from year to year.
//!
//! - Exchange: class (transmitters and a letter A to F) and ARRL/RAC
//!   section, or DX.
//! - Each station once per band per mode (phone, CW, digital).
//! - Points: phone 1, CW 2, digital 2.
//! - Score: contact points times the power multiplier, plus bonus points
//!   (after the multiplier).

use crate::{Field, Kind, Points, Rules, Scope, MAX_FIELDS};

/// The contest rules for the log.
pub fn rules() -> Rules {
    let mut exchange = [Kind::Any; MAX_FIELDS];
    exchange[0] = Kind::Class;
    exchange[1] = Kind::Section;
    let mut contest = Field::new();
    contest.set(b"ARRL-FD");
    Rules {
        contest,
        exchange,
        fields: 2,
        dupe: Scope::PerBandMode,
        points: Points {
            cw: 2,
            phone: 1,
            data: 2,
        },
        mult: None,
    }
}

/// Entry class letter.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Class {
    /// Club or group of 3 or more, portable, power not from the mains.
    A,
    /// One or two people, portable.
    B,
    /// Mobile.
    C,
    /// Home station, commercial power.
    D,
    /// Home station, emergency power.
    E,
    /// Emergency Operations Center.
    F,
}

impl Class {
    pub fn letter(self) -> u8 {
        b"ABCDEF"[self as usize]
    }
    pub fn from_letter(l: u8) -> Option<Class> {
        [Class::A, Class::B, Class::C, Class::D, Class::E, Class::F]
            .into_iter()
            .find(|c| c.letter() == l.to_ascii_uppercase())
    }
}

/// Where the power came from.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Source {
    /// Mains, a motor generator, or batteries charged from either.
    Commercial,
    /// Batteries, solar, wind, water: neither mains nor a generator.
    Natural,
}

/// The power multiplier from the highest output power used (milliwatts):
/// 5 for 5 W or less on natural power, 2 for 5 W or less otherwise or for
/// up to 100 W, 1 above 100 W.
pub fn power_multiplier(max_mw: u32, source: Source) -> u32 {
    if max_mw <= 5_000 && source == Source::Natural {
        5
    } else if max_mw <= 100_000 {
        2
    } else {
        1
    }
}

/// A bonus the operator claims. Counts are what happened; the caps and the
/// classes allowed are applied by [`bonus_points`].
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Bonus {
    /// 100% emergency power: 100 per transmitter, at most 20 (A, B, C, E, F).
    EmergencyPower { transmitters: u8 },
    /// Media publicity: 100.
    Media,
    /// Set up in a public place: 100 (A, B, F).
    PublicLocation,
    /// Public information table: 100 (A, B, F).
    InformationTable,
    /// Message to the Section Manager or SEC by radio: 100.
    MessageToSm,
    /// Formal messages handled: 10 each, at most 10.
    Messages { count: u8 },
    /// A satellite contact: 100 (A, B, F).
    Satellite,
    /// Five contacts on natural power: 100 (A, B, E, F).
    AlternatePower,
    /// W1AW or K6KPH bulletin copied: 100.
    Bulletin,
    /// Educational activity: 100 (A, F; D and E only as a club of 3 or more,
    /// which the operator must judge).
    Educational,
    /// Visit by an elected official: 100.
    ElectedOfficial,
    /// Visit by a served agency's representative: 100.
    AgencyVisit,
    /// Contacts made by the GOTA station: 5 each, no cap (A, F).
    GotaContacts { count: u16 },
    /// GOTA coach supervising 10 or more contacts: 100 (A, F).
    GotaCoach,
    /// Entry submitted on the web: 50.
    WebSubmission,
    /// Youth (18 or under) who made a contact: 20 each, at most 5 (class B:
    /// at most 2).
    Youth { count: u8 },
    /// Social media promotion: 100.
    SocialMedia,
    /// Safety officer with the checklist: 100 (A only).
    SafetyOfficer,
    /// Site responsibilities with the checklist: 50 (B, C, D, E, F).
    SiteResponsibilities,
}

impl Bonus {
    /// Which kind of bonus (one of each counts), 0..19.
    fn kind(self) -> usize {
        match self {
            Bonus::EmergencyPower { .. } => 0,
            Bonus::Media => 1,
            Bonus::PublicLocation => 2,
            Bonus::InformationTable => 3,
            Bonus::MessageToSm => 4,
            Bonus::Messages { .. } => 5,
            Bonus::Satellite => 6,
            Bonus::AlternatePower => 7,
            Bonus::Bulletin => 8,
            Bonus::Educational => 9,
            Bonus::ElectedOfficial => 10,
            Bonus::AgencyVisit => 11,
            Bonus::GotaContacts { .. } => 12,
            Bonus::GotaCoach => 13,
            Bonus::WebSubmission => 14,
            Bonus::Youth { .. } => 15,
            Bonus::SocialMedia => 16,
            Bonus::SafetyOfficer => 17,
            Bonus::SiteResponsibilities => 18,
        }
    }

    /// Kind numbers as the C interface gives them (same order as `kind`).
    pub fn from_kind(kind: u8, count: u16) -> Option<Bonus> {
        let c8 = u8::try_from(count).unwrap_or(u8::MAX);
        Some(match kind {
            0 => Bonus::EmergencyPower { transmitters: c8 },
            1 => Bonus::Media,
            2 => Bonus::PublicLocation,
            3 => Bonus::InformationTable,
            4 => Bonus::MessageToSm,
            5 => Bonus::Messages { count: c8 },
            6 => Bonus::Satellite,
            7 => Bonus::AlternatePower,
            8 => Bonus::Bulletin,
            9 => Bonus::Educational,
            10 => Bonus::ElectedOfficial,
            11 => Bonus::AgencyVisit,
            12 => Bonus::GotaContacts { count },
            13 => Bonus::GotaCoach,
            14 => Bonus::WebSubmission,
            15 => Bonus::Youth { count: c8 },
            16 => Bonus::SocialMedia,
            17 => Bonus::SafetyOfficer,
            18 => Bonus::SiteResponsibilities,
            _ => return None,
        })
    }

    /// Points this bonus is worth to a station of `class`, caps applied;
    /// 0 if the class may not claim it.
    pub fn points(self, class: Class) -> u32 {
        use Class::*;
        let any = |cs: &[Class]| cs.contains(&class);
        match self {
            Bonus::EmergencyPower { transmitters } if any(&[A, B, C, E, F]) => {
                100 * u32::from(transmitters.min(20))
            }
            Bonus::Media
            | Bonus::MessageToSm
            | Bonus::Bulletin
            | Bonus::ElectedOfficial
            | Bonus::AgencyVisit
            | Bonus::SocialMedia => 100,
            Bonus::PublicLocation | Bonus::InformationTable | Bonus::Satellite
                if any(&[A, B, F]) =>
            {
                100
            }
            Bonus::Messages { count } => 10 * u32::from(count.min(10)),
            Bonus::AlternatePower if any(&[A, B, E, F]) => 100,
            Bonus::Educational if any(&[A, D, E, F]) => 100,
            Bonus::GotaContacts { count } if any(&[A, F]) => 5 * u32::from(count),
            Bonus::GotaCoach if any(&[A, F]) => 100,
            Bonus::WebSubmission => 50,
            Bonus::Youth { count } if class == B => 20 * u32::from(count.min(2)),
            Bonus::Youth { count } => 20 * u32::from(count.min(5)),
            Bonus::SafetyOfficer if class == A => 100,
            Bonus::SiteResponsibilities if any(&[B, C, D, E, F]) => 50,
            _ => 0,
        }
    }
}

/// Bonus points for a list of claims: each kind counts once (the last claim
/// of a kind wins, so a count can be corrected by claiming it again).
pub fn bonus_points(class: Class, claims: &[Bonus]) -> u32 {
    let mut best = [0u32; 19];
    for b in claims {
        best[b.kind()] = b.points(class);
    }
    best.iter().sum()
}

/// The Field Day score: contact points times the power multiplier, plus
/// the bonus points.
pub fn score(qso_points: u32, power_mult: u32, bonus: u32) -> u32 {
    qso_points.saturating_mul(power_mult).saturating_add(bonus)
}

/// The class as sent in the exchange ("3A"): `transmitters` 1..=99. `None`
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
