//! The stateless question: does this contact count toward this award
//! variant, and if not, why not (one reason).

use awards::{band, entities, states, AwardQso};

use crate::geo::Loc;
use crate::mode::{self, DATA, PHONE};
use crate::reason::Reason;
use crate::rule::{band_in, mode_in, Family, LocationRule, Rule, Unit, SLOT_60M, SLOT_6M};

/// The credit being asked about.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Credit {
    /// A worked contact (confirmation not required).
    Worked,
    /// A confirmed contact (the confirmation must be one the award takes).
    Confirmed,
}

/// The answer.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Verdict {
    /// The contact counts.
    Counts,
    /// It does not count, for this reason.
    DoesNotCount(Reason),
}

impl Verdict {
    pub fn counts(self) -> bool {
        self == Verdict::Counts
    }
    /// The reason, or [`Reason::None`] when it counts.
    pub fn reason(self) -> Reason {
        match self {
            Verdict::Counts => Reason::None,
            Verdict::DoesNotCount(r) => r,
        }
    }
}

/// A contact to classify: the award view of a QSO, plus the few things a
/// single [`AwardQso`] cannot carry — whether the QSO was cross-band or
/// cross-mode, and where we were operating (for the location circle).
#[derive(Clone, Copy, Debug)]
pub struct Contact<'a> {
    pub q: &'a AwardQso,
    /// The QSO used different bands each way (not counting an intentional
    /// satellite contact).
    pub cross_band: bool,
    /// We and they used different modes.
    pub cross_mode: bool,
    /// Our operating position for this contact.
    pub here: Loc,
    /// Our award home/reference position.
    pub home: Loc,
}

impl<'a> Contact<'a> {
    /// A plain contact (not cross-band or cross-mode, position unknown).
    pub fn new(q: &'a AwardQso) -> Self {
        Contact {
            q,
            cross_band: false,
            cross_mode: false,
            here: Loc::new(),
            home: Loc::new(),
        }
    }
}

enum Mob {
    Aero,
    Mari,
}

/// Aeronautical (/AM) or maritime (/MM) mobile, from the call's segments.
fn mobile(call: &[u8]) -> Option<Mob> {
    call.split(|&b| b == b'/').find_map(|seg| {
        if seg.eq_ignore_ascii_case(b"AM") {
            Some(Mob::Aero)
        } else if seg.eq_ignore_ascii_case(b"MM") {
            Some(Mob::Mari)
        } else {
            None
        }
    })
}

/// The digital-voice systems: counted as Phone, never as Digital.
fn is_digital_voice(name: &[u8]) -> bool {
    [
        "DV", "DMR", "DSTAR", "C4FM", "M17", "FREEDV", "YSF", "P25", "NXDN",
    ]
    .iter()
    .any(|m| name.eq_ignore_ascii_case(m.as_bytes()))
}

/// The valid continent codes.
fn is_continent(c: &[u8]) -> bool {
    ["NA", "SA", "EU", "AF", "OC", "AS", "AN"]
        .iter()
        .any(|x| c.eq_ignore_ascii_case(x.as_bytes()))
}

/// The state code a contact credits, with DC folded into Maryland; empty
/// slice when there is none.
pub fn state_code(q: &AwardQso) -> &[u8] {
    let s = q.state.as_bytes();
    if s.eq_ignore_ascii_case(b"DC") {
        b"MD"
    } else {
        s
    }
}

/// Does the award accept how this contact was confirmed? An award with no
/// confirmation set (POTA/SOTA/WWFF) takes the contact itself.
pub fn confirmed(rule: &Rule, qsl: u8) -> bool {
    rule.confirm == 0 || (qsl & rule.confirm) != 0
}

/// The grid a contact credits (its own, or a grid it straddled), 4 chars.
fn grid4(q: &AwardQso) -> Option<[u8; 4]> {
    for src in [q.base.grid.as_bytes(), q.vucc.as_bytes()] {
        if let Some(g) = src.get(..4) {
            if awards::tracker::grid_index(g).is_some() {
                let mut out = [0u8; 4];
                out.copy_from_slice(g);
                out.make_ascii_uppercase();
                return Some(out);
            }
        }
    }
    None
}

fn check_unit(rule: &Rule, q: &AwardQso) -> Result<(), Reason> {
    match rule.unit {
        Unit::Entity => {
            if q.dxcc == 0 {
                return Err(Reason::NotThisUnit);
            }
            if rule.current_only && !entities::is_current(q.dxcc) {
                return Err(Reason::NotThisUnit);
            }
            Ok(())
        }
        Unit::State => {
            if !states::US_ENTITIES.contains(&q.dxcc) {
                return Err(Reason::NotThisUnit);
            }
            let s = state_code(q);
            if s.is_empty() {
                return Err(Reason::StateNotKnown);
            }
            if states::index(s).is_none() {
                return Err(Reason::NotThisUnit);
            }
            Ok(())
        }
        Unit::CqZone => {
            if (1..=40).contains(&q.cqz) {
                Ok(())
            } else {
                Err(Reason::NotThisUnit)
            }
        }
        Unit::Continent => {
            if is_continent(q.cont.as_bytes()) {
                Ok(())
            } else {
                Err(Reason::NotThisUnit)
            }
        }
        Unit::Grid => {
            if grid4(q).is_some() {
                Ok(())
            } else {
                Err(Reason::NotThisUnit)
            }
        }
        Unit::Prefix => {
            if awards::call::Call::parse(q.base.call.as_bytes()).is_ok() {
                Ok(())
            } else {
                Err(Reason::NotThisUnit)
            }
        }
        Unit::Iota => {
            if q.iota.is_empty() {
                Err(Reason::NotThisUnit)
            } else {
                Ok(())
            }
        }
        Unit::ParkTheir => unit_present(q.pota.as_bytes()),
        Unit::ParkMine => unit_present(q.my_pota.as_bytes()),
        Unit::SummitTheir => unit_present(q.sota.as_bytes()),
        Unit::SummitMine => unit_present(q.my_sota.as_bytes()),
        // No field in the shared QSO record: these cannot be credited here.
        Unit::County | Unit::WwffRef => Err(Reason::NotThisUnit),
    }
}

fn unit_present(s: &[u8]) -> Result<(), Reason> {
    if s.is_empty() {
        Err(Reason::NotThisUnit)
    } else {
        Ok(())
    }
}

/// Does `c` count toward `rule` for the `want` credit? If not, the one
/// reason why.
pub fn classify(c: &Contact<'_>, rule: &Rule, want: Credit) -> Verdict {
    let q = c.q;
    let dnc = Verdict::DoesNotCount;

    // 0. a usable contact at all
    if q.base.validate().is_err() {
        return dnc(Reason::BadContact);
    }
    // 1. a cross-mode QSO counts for nothing
    if c.cross_mode {
        return dnc(Reason::CrossMode);
    }
    // 2. relayed (repeater, hotspot, reflector, internet link)
    if q.relayed() {
        let p = q.prop.as_bytes();
        return dnc(if p.eq_ignore_ascii_case(b"RPT") {
            Reason::ViaRepeater
        } else {
            Reason::ViaLink
        });
    }
    // 3. ship or aircraft, where the award does not count them
    match mobile(q.base.call.as_bytes()) {
        Some(Mob::Aero) if !rule.allow_aero => return dnc(Reason::ShipOrAircraft),
        Some(Mob::Mari) if !rule.allow_mari => return dnc(Reason::ShipOrAircraft),
        _ => {}
    }
    // 4. satellite: counts only where the satellite slot is in the mask
    let is_sat = q.satellite();
    if is_sat && !band_in(rule, band::SAT) {
        return dnc(Reason::SatelliteOnlyForSatAward);
    }
    // 5. cross-band (a satellite QSO is cross-band by nature)
    if c.cross_band && !rule.cross_band_ok && !is_sat {
        return dnc(Reason::CrossBand);
    }
    // 6. band
    let slot = match band::of(q) {
        Some(s) => s,
        None => return dnc(Reason::BandNotInAward),
    };
    if !band_in(rule, slot) {
        let r = if matches!(rule.family, Family::Vucc | Family::Ffma) && slot < SLOT_6M {
            Reason::Hf
        } else if slot == SLOT_60M {
            Reason::SixtyMeters
        } else {
            Reason::BandNotInAward
        };
        return dnc(r);
    }
    // 7. days
    if rule.first_day != 0 && q.base.date < rule.first_day {
        return dnc(Reason::BeforeFirstDay);
    }
    if rule.last_day != 0 && q.base.date > rule.last_day {
        return dnc(Reason::AfterLastDay);
    }
    // 8. mode class, then a required submode
    let name = q.base.mode.as_bytes();
    if !mode_in(rule, name) {
        let r = if rule.modes & DATA != 0 && rule.modes & PHONE == 0 && is_digital_voice(name) {
            Reason::DigitalVoiceIsPhone
        } else {
            Reason::ModeNotInAward
        };
        return dnc(r);
    }
    if let Some(sub) = rule.submode {
        if !name.eq_ignore_ascii_case(sub.as_bytes()) {
            return dnc(Reason::ModeNotInAward);
        }
    }
    // 9. the award's unit
    if let Err(reason) = check_unit(rule, q) {
        return dnc(reason);
    }
    // 10. the location circle
    match rule.location {
        LocationRule::Within(m) if !crate::geo::within(c.here, c.home, m) => {
            return dnc(Reason::OutsideLocationCircle);
        }
        // WAC's "all from one entity" is a submission-level rule about our
        // own operating entity; with no home entity carried here it passes.
        LocationRule::SameEntity | LocationRule::Within(_) | LocationRule::None => {}
    }
    // 11. the confirmation, when a confirmed credit is asked for
    if want == Credit::Confirmed && !confirmed(rule, q.qsl) {
        return dnc(Reason::ConfirmNotAccepted);
    }
    Verdict::Counts
}

/// Convenience: the band slot a contact credits ([`awards::band::of`]), and
/// an endorsement band slot for an award (the band, when it is one the
/// award offers an endorsement on — never 60 m, 4 m or satellite).
pub fn endorsement_band(c: &Contact<'_>, award: crate::rule::Award) -> Option<usize> {
    let rule = award.rule();
    if !classify(c, rule, Credit::Worked).counts() {
        return None;
    }
    let slot = band::of(c.q)?;
    // Endorsement bands are the terrestrial bands the award counts; 60 m,
    // 4 m and the satellite slot never carry a band endorsement.
    if slot == SLOT_60M || slot == band::SAT || slot == 13 {
        return None;
    }
    Some(slot)
}

/// The WAS mode sticker a contact earns, if any (only for a contact that
/// counts for WAS Digital).
pub fn was_sticker(c: &Contact<'_>) -> Option<&'static str> {
    if classify(c, crate::rule::Award::WasDigital.rule(), Credit::Worked).counts()
        || classify(c, crate::rule::Award::WasMixed.rule(), Credit::Worked).counts()
    {
        mode::was_sticker(c.q.base.mode.as_bytes())
    } else {
        None
    }
}
