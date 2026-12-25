//! The rule table: one row per award and variant, as data.
//!
//! Each [`Rule`] says which contacts count toward that award variant: the
//! unit it is about, the bands and modes that count, the days it runs, the
//! confirmations it accepts, the location circle, whether cross-band and
//! ship/aircraft stations count, and whether the rules were actually
//! checked against the sponsor's published rules.
//!
//! Rules read 2026-12-25 from each sponsor's own published rules (ARRL DXCC,
//! WAS, VUCC, FFMA, WAC, Triple Play, America 250; POTA; SOTA; WWFF). WAZ,
//! WPX, IOTA and USA-CA are present with **strict defaults** and marked
//! "rules not checked".

use crate::mode::{self, ANY, CW, DATA, IMAGE, PHONE};

/// Confirmation accepted by the ARRL-style awards: a paper card or LoTW
/// (never eQSL).
const CARD_LOTW: u8 = awards::QSL_CARD | awards::QSL_LOTW;
/// LoTW only (Triple Play, America 250 WAS).
const LOTW: u8 = awards::QSL_LOTW;

const fn mask(slots: &[usize]) -> u32 {
    let mut m = 0u32;
    let mut i = 0;
    while i < slots.len() {
        m |= 1u32 << slots[i];
        i += 1;
    }
    m
}

/// 60 m band slot.
pub const SLOT_60M: usize = 4;
/// 6 m band slot (VUCC and FFMA start here).
pub const SLOT_6M: usize = 12;

/// HF/VHF/UHF amateur bands the ARRL awards count: 160–9 cm, without 60 m,
/// 4 m (not a US band) and the LF/MF bands, and without satellite.
const ALL: u32 = mask(&[2, 3, 5, 6, 7, 8, 9, 10, 11, 12, 14, 15, 16, 17, 18, 19, 20]);
/// DXCC Challenge: 160–6 m without 60 m.
const CHALLENGE: u32 = mask(&[2, 3, 5, 6, 7, 8, 9, 10, 11, 12]);
/// Five-band awards: 80/40/20/15/10 m.
const FIVE: u32 = mask(&[3, 5, 7, 9, 11]);
/// VUCC: 6 m and up, and satellite.
const VUCC: u32 = mask(&[12, 14, 15, 16, 17, 18, 19, 20, 21]);
/// FFMA: 6 m only.
const FFMA: u32 = mask(&[12]);
/// Satellite slot only.
const SATM: u32 = mask(&[21]);
/// Every slot (POTA/SOTA/WWFF count any band, 60 m and satellite included).
const EVERY: u32 = mask(&[
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
]);

/// Which real-world thing an award counts.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Unit {
    /// DXCC entity (ADIF `DXCC`).
    Entity,
    /// US state (WAS).
    State,
    /// CQ zone (WAZ).
    CqZone,
    /// Continent (WAC).
    Continent,
    /// Maidenhead grid (VUCC, FFMA).
    Grid,
    /// Callsign prefix (WPX).
    Prefix,
    /// IOTA island group.
    Iota,
    /// US county (USA-CA); ShackBox has no county field, so not evaluated.
    County,
    /// Their POTA park (hunter).
    ParkTheir,
    /// Our POTA park (activator).
    ParkMine,
    /// Their SOTA summit (chaser).
    SummitTheir,
    /// Our SOTA summit (activator).
    SummitMine,
    /// WWFF reference; ShackBox has no WWFF field, so not evaluated.
    WwffRef,
}

/// Where a satellite contact counts (relative to this award's band mask):
/// a satellite QSO counts only when the satellite slot is in the mask.
///
/// Where the location constraint of an award is measured.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum LocationRule {
    /// No location constraint.
    None,
    /// Every contact within this many metres of the home position.
    Within(u64),
    /// Every contact from the one home DXCC entity (WAC).
    SameEntity,
}

/// The award family, for grouping variants in [`crate::evaluate`].
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Family {
    Dxcc,
    Was,
    Vucc,
    Ffma,
    Wac,
    Waz,
    Wpx,
    Iota,
    UsaCa,
    Pota,
    Sota,
    Wwff,
}

/// Every award variant the table knows, in family order.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(u8)]
pub enum Award {
    DxccMixed = 0,
    DxccCw,
    DxccPhone,
    DxccDigital,
    DxccSat,
    DxccChallenge,
    Dxcc5Band,
    WasMixed,
    WasCw,
    WasPhone,
    WasDigital,
    WasRtty,
    WasSat,
    WasTriplePlay,
    WasAmerica250,
    Was5Band,
    Vucc,
    Ffma,
    WacPhone,
    WacCw,
    WacDigital,
    WacImage,
    WacSat,
    Waz,
    Wpx,
    Iota,
    UsaCa,
    PotaHunter,
    PotaActivator,
    SotaChaser,
    SotaActivator,
    Wwff,
}

/// The number of award variants.
pub const AWARDS: usize = 32;

impl Award {
    /// The award variant of an index, or `None`.
    pub fn from_index(i: usize) -> Option<Award> {
        RULES.get(i).map(|r| r.award)
    }

    /// Its index in the table.
    pub fn index(self) -> usize {
        self as usize
    }

    /// Its rule row.
    pub fn rule(self) -> &'static Rule {
        // The table is in enum order, so the index is the discriminant.
        &RULES[self as usize]
    }
}

/// One row of the rule table.
#[derive(Clone, Copy, Debug)]
pub struct Rule {
    /// The variant this row describes.
    pub award: Award,
    /// Its family.
    pub family: Family,
    /// What it counts.
    pub unit: Unit,
    /// Band slots that count (bit per [`awards::band`] slot; the satellite
    /// slot in the mask means a satellite QSO counts).
    pub bands: u32,
    /// Mode classes that count ([`mode`] bits).
    pub modes: u8,
    /// A required ADIF submode (WAS RTTY), or `None`.
    pub submode: Option<&'static str>,
    /// First UTC day that counts, YYYYMMDD (0 = no limit).
    pub first_day: u32,
    /// Last UTC day that counts, YYYYMMDD (0 = no limit).
    pub last_day: u32,
    /// Confirmations accepted ([`awards::QSL_CARD`] etc.); 0 means the
    /// contact is its own credit (POTA/SOTA/WWFF).
    pub confirm: u8,
    /// The location constraint.
    pub location: LocationRule,
    /// Do cross-band contacts count?
    pub cross_band_ok: bool,
    /// Do aeronautical-mobile (/AM) stations count?
    pub allow_aero: bool,
    /// Do maritime-mobile (/MM) stations count?
    pub allow_mari: bool,
    /// Current DXCC entities only (DXCC Challenge).
    pub current_only: bool,
    /// Were the rules actually checked against the sponsor's rules?
    pub checked: bool,
}

const fn r(
    award: Award,
    family: Family,
    unit: Unit,
    bands: u32,
    modes: u8,
    first_day: u32,
    checked: bool,
) -> Rule {
    Rule {
        award,
        family,
        unit,
        bands,
        modes,
        submode: None,
        first_day,
        last_day: 0,
        confirm: CARD_LOTW,
        location: LocationRule::None,
        cross_band_ok: true,
        allow_aero: false,
        allow_mari: false,
        current_only: false,
        checked,
    }
}

/// LoTW-only confirmation (Triple Play, America 250 WAS).
const fn lotw_only(rule: Rule) -> Rule {
    Rule {
        confirm: LOTW,
        ..rule
    }
}

/// POTA/SOTA/WWFF: the contact itself is the credit, and a ship or aircraft
/// station counts.
const fn worked_credit(rule: Rule) -> Rule {
    Rule {
        confirm: 0,
        allow_aero: true,
        allow_mari: true,
        ..rule
    }
}

/// WAS's "within 50 miles of each other" location rule.
const fn was(rule: Rule) -> Rule {
    Rule {
        location: LocationRule::Within(crate::geo::MILES_50),
        ..rule
    }
}

/// WAC's "all from the one home entity" location rule.
const fn wac(rule: Rule) -> Rule {
    Rule {
        location: LocationRule::SameEntity,
        ..rule
    }
}

// The three ARRL start dates, YYYYMMDD.
const DXCC_START: u32 = 19451115;
const CW_START: u32 = 19750101;
const SAT_START: u32 = 19650301;

/// The rule table, in [`Award`] order (index == discriminant).
pub static RULES: [Rule; AWARDS] = {
    use Award::*;
    use Family as F;
    use Unit as U;
    [
        // ---- DXCC ----
        r(DxccMixed, F::Dxcc, U::Entity, ALL, ANY, DXCC_START, true),
        r(DxccCw, F::Dxcc, U::Entity, ALL, CW, CW_START, true),
        r(DxccPhone, F::Dxcc, U::Entity, ALL, PHONE, DXCC_START, true),
        // DXCC Digital is DATA; whether image (SSTV) counts as Digital is
        // left open (see the note in classify), so this row counts DATA.
        r(DxccDigital, F::Dxcc, U::Entity, ALL, DATA, DXCC_START, true),
        r(DxccSat, F::Dxcc, U::Entity, SATM, ANY, SAT_START, true),
        Rule {
            current_only: true,
            ..r(
                DxccChallenge,
                F::Dxcc,
                U::Entity,
                CHALLENGE,
                ANY,
                DXCC_START,
                true,
            )
        },
        r(Dxcc5Band, F::Dxcc, U::Entity, FIVE, ANY, DXCC_START, true),
        // ---- WAS (all contacts within 50 miles of each other) ----
        was(r(WasMixed, F::Was, U::State, ALL, ANY, 0, true)),
        was(r(WasCw, F::Was, U::State, ALL, CW, 0, true)),
        was(r(WasPhone, F::Was, U::State, ALL, PHONE, 0, true)),
        was(r(WasDigital, F::Was, U::State, ALL, DATA, 0, true)),
        Rule {
            submode: Some("RTTY"),
            ..was(r(WasRtty, F::Was, U::State, ALL, DATA, 0, true))
        },
        was(r(WasSat, F::Was, U::State, SATM, ANY, 0, true)),
        lotw_only(was(r(
            WasTriplePlay,
            F::Was,
            U::State,
            ALL,
            CW | PHONE | DATA,
            20090101,
            true,
        ))),
        Rule {
            last_day: 20261231,
            ..lotw_only(was(r(
                WasAmerica250,
                F::Was,
                U::State,
                ALL,
                ANY,
                20260101,
                true,
            )))
        },
        was(r(Was5Band, F::Was, U::State, FIVE, ANY, 0, true)),
        // ---- VUCC / FFMA ----
        Rule {
            cross_band_ok: false,
            allow_mari: true,
            location: LocationRule::Within(crate::geo::KM_200),
            ..r(Vucc, F::Vucc, U::Grid, VUCC, ANY, 19830101, true)
        },
        r(Ffma, F::Ffma, U::Grid, FFMA, ANY, 0, true),
        // ---- WAC (all contacts from the one home entity) ----
        wac(r(WacPhone, F::Wac, U::Continent, ALL, PHONE, 0, true)),
        wac(r(WacCw, F::Wac, U::Continent, ALL, CW, 0, true)),
        wac(r(WacDigital, F::Wac, U::Continent, ALL, DATA, 0, true)),
        wac(r(WacImage, F::Wac, U::Continent, ALL, IMAGE, 0, true)),
        wac(r(WacSat, F::Wac, U::Continent, SATM, ANY, 0, true)),
        // ---- not checked: strict defaults ----
        r(Waz, F::Waz, U::CqZone, ALL, ANY, 0, false),
        r(Wpx, F::Wpx, U::Prefix, ALL, ANY, 0, false),
        r(Iota, F::Iota, U::Iota, ALL, ANY, 0, false),
        r(UsaCa, F::UsaCa, U::County, ALL, ANY, 0, false),
        // ---- POTA / SOTA / WWFF (worked = credit) ----
        worked_credit(r(PotaHunter, F::Pota, U::ParkTheir, EVERY, ANY, 0, true)),
        worked_credit(r(PotaActivator, F::Pota, U::ParkMine, EVERY, ANY, 0, true)),
        worked_credit(r(SotaChaser, F::Sota, U::SummitTheir, EVERY, ANY, 0, true)),
        worked_credit(r(
            SotaActivator,
            F::Sota,
            U::SummitMine,
            EVERY,
            ANY,
            0,
            true,
        )),
        worked_credit(r(Wwff, F::Wwff, U::WwffRef, EVERY, ANY, 0, true)),
    ]
};

/// Does this band slot count for this rule?
pub fn band_in(rule: &Rule, slot: usize) -> bool {
    slot < 32 && rule.bands & (1u32 << slot) != 0
}

/// Does this mode class count for this rule?
pub fn mode_in(rule: &Rule, mode_name: &[u8]) -> bool {
    rule.modes & mode::class(mode_name) != 0
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn table_is_in_enum_order() {
        for (i, rule) in RULES.iter().enumerate() {
            assert_eq!(rule.award as usize, i);
            assert_eq!(rule.award.rule().award, rule.award);
        }
        assert_eq!(RULES.len(), AWARDS);
    }

    #[test]
    fn sixty_and_sat_excluded_from_dxcc_mixed() {
        let m = Award::DxccMixed.rule();
        assert!(!band_in(m, SLOT_60M));
        assert!(!band_in(m, awards::band::SAT));
        assert!(band_in(m, 7)); // 20 m
    }

    #[test]
    fn checked_flags() {
        assert!(Award::DxccMixed.rule().checked);
        assert!(!Award::Waz.rule().checked);
        assert!(!Award::Wpx.rule().checked);
        assert!(!Award::Iota.rule().checked);
        assert!(!Award::UsaCa.rule().checked);
    }
}
