//! For a candidate (a station we might work) and the awards that are on,
//! the status of each award and the one flag worth showing.

use crate::classify::{classify, Contact, Credit};
use crate::reason::Reason;
use crate::rule::{Award, Family, AWARDS};
use crate::store::{Needed, FULL_FFMA, FULL_IOTA, FULL_PFX, FULL_REFS, FULL_VUCC};

/// Where a candidate stands for one award.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum AwardStatus {
    /// It does not count, for this reason.
    DoesNotCount(Reason),
    /// A new unit (never worked).
    New,
    /// Worked, but new on this band.
    NewOnBand,
    /// Worked, but new on this mode.
    NewOnMode,
    /// Worked, but new on this band and this mode.
    NewOnBandAndMode,
    /// Worked, but not yet confirmed in a way the award accepts.
    WorkedNotConfirmed,
    /// Already confirmed (nothing new here).
    Confirmed,
}

impl AwardStatus {
    /// Is the unit itself new (never worked)?
    pub fn is_new_unit(self) -> bool {
        matches!(self, AwardStatus::New)
    }
    /// Is it new on a band or mode (but the unit is already worked)?
    pub fn is_new_band_or_mode(self) -> bool {
        matches!(
            self,
            AwardStatus::NewOnBand | AwardStatus::NewOnMode | AwardStatus::NewOnBandAndMode
        )
    }
    pub fn counts(self) -> bool {
        !matches!(self, AwardStatus::DoesNotCount(_))
    }
}

/// The one flag to show for a candidate, highest-priority first.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(u8)]
pub enum Flag {
    /// Nothing worth flagging.
    None = 0,
    /// A new DXCC entity.
    NewEntity,
    /// A new CQ zone or continent.
    NewZone,
    /// A new state.
    NewState,
    /// A worked entity, new on this band or mode.
    NewEntityBandMode,
    /// A worked state, new on this band or mode.
    NewStateBandMode,
    /// A new grid on a VUCC band (or for FFMA).
    NewGrid,
    /// A new IOTA group.
    NewIota,
    /// A new park, summit or reference.
    NewReference,
    /// A new WPX prefix.
    NewPrefix,
    /// A possibly-new state (the state is a guess): never the "new" flag.
    MaybeState,
    /// An award unit worked but not yet confirmed.
    WorkedNotConfirmed,
    /// A call the operator wants.
    WantedCall,
}

/// A station we might work.
pub struct Candidate<'a> {
    /// The contact as it would be logged.
    pub c: Contact<'a>,
    /// Is the state certain? A guessed state never yields the "new" flag.
    pub state_sure: bool,
    /// If the state is not certain, the states the grid could be in
    /// (two-letter codes); used only for the "maybe new" flag.
    pub maybe_states: &'a [[u8; 2]],
    /// The operator wants this call (a wanted-call list the caller keeps).
    pub wanted: bool,
}

impl<'a> Candidate<'a> {
    pub fn new(c: Contact<'a>) -> Self {
        Candidate {
            c,
            state_sure: true,
            maybe_states: &[],
            wanted: false,
        }
    }
}

/// Which awards are on.
#[derive(Clone, Copy)]
pub struct On {
    pub variant: [bool; AWARDS],
}

impl Default for On {
    fn default() -> Self {
        On::none()
    }
}

impl On {
    /// Nothing on.
    pub const fn none() -> Self {
        On {
            variant: [false; AWARDS],
        }
    }
    /// Everything on.
    pub const fn all() -> Self {
        On {
            variant: [true; AWARDS],
        }
    }
    pub fn set(&mut self, a: Award, on: bool) {
        if let Some(v) = self.variant.get_mut(a.index()) {
            *v = on;
        }
    }
    pub fn is_on(&self, a: Award) -> bool {
        self.variant.get(a.index()).copied().unwrap_or(false)
    }
    /// The on-set as a bit per award index (the 32 variants fit in a u32).
    pub fn to_mask(&self) -> u32 {
        let mut m = 0u32;
        for (i, &on) in self.variant.iter().enumerate() {
            if on && i < 32 {
                m |= 1 << i;
            }
        }
        m
    }
    /// Build an on-set from a bit-per-award mask.
    pub fn from_mask(mask: u32) -> Self {
        let mut on = On::none();
        for (i, v) in on.variant.iter_mut().enumerate() {
            if i < 32 {
                *v = mask & (1 << i) != 0;
            }
        }
        on
    }
    /// Is any variant of this family on?
    pub fn family_on(&self, f: Family) -> bool {
        crate::rule::RULES
            .iter()
            .any(|r| r.family == f && self.is_on(r.award))
    }
}

/// The result of evaluating a candidate.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Outcome {
    /// The one flag to show.
    pub flag: Flag,
    /// How many other (lower-priority) flags also apply.
    pub more: u8,
    /// For [`Flag::MaybeState`]: how many possible states are not yet worked.
    pub maybe_states: u8,
}

impl Needed {
    /// Where a candidate stands for one award.
    pub fn status(&self, c: &Contact<'_>, award: Award) -> AwardStatus {
        let rule = award.rule();
        let v = classify(c, rule, Credit::Worked);
        if !v.counts() {
            return AwardStatus::DoesNotCount(v.reason());
        }
        // For the list-backed families: a full list must not claim a
        // false "new", so a unit absent from it then reads as already held.
        let list_credit = |list: u8, present: bool, conf: bool| {
            if present {
                if conf || rule.confirm == 0 {
                    AwardStatus::Confirmed
                } else {
                    AwardStatus::WorkedNotConfirmed
                }
            } else if self.full & list != 0 {
                AwardStatus::Confirmed
            } else {
                AwardStatus::New
            }
        };
        match rule.family {
            Family::Dxcc | Family::Was | Family::Wac | Family::Waz => {
                match self.grid_status(rule.family, c.q) {
                    None => AwardStatus::New,
                    Some((wany, wband, wmode, cany)) => {
                        if !wany {
                            AwardStatus::New
                        } else if !wband && !wmode {
                            AwardStatus::NewOnBandAndMode
                        } else if !wband {
                            AwardStatus::NewOnBand
                        } else if !wmode {
                            AwardStatus::NewOnMode
                        } else if cany || rule.confirm == 0 {
                            AwardStatus::Confirmed
                        } else {
                            AwardStatus::WorkedNotConfirmed
                        }
                    }
                }
            }
            Family::Vucc => {
                let (p, cf) = self.grid_list_status(c.q, false).unwrap_or((false, false));
                list_credit(FULL_VUCC, p, cf)
            }
            Family::Ffma => {
                let (p, cf) = self.grid_list_status(c.q, true).unwrap_or((false, false));
                list_credit(FULL_FFMA, p, cf)
            }
            Family::Pota => {
                let (text, kind) = if award == Award::PotaHunter {
                    (c.q.pota.as_bytes(), Needed::REF_POTA_THEIR)
                } else {
                    (c.q.my_pota.as_bytes(), Needed::REF_POTA_MINE)
                };
                let (p, cf) = self.ref_status(text, kind);
                list_credit(FULL_REFS, p, cf)
            }
            Family::Sota => {
                let (text, kind) = if award == Award::SotaChaser {
                    (c.q.sota.as_bytes(), Needed::REF_SOTA_THEIR)
                } else {
                    (c.q.my_sota.as_bytes(), Needed::REF_SOTA_MINE)
                };
                let (p, cf) = self.ref_status(text, kind);
                list_credit(FULL_REFS, p, cf)
            }
            Family::Iota => match awards::tracker::iota_index(c.q.iota.as_bytes()) {
                Some(id) => {
                    let (p, cf) = self.iota_status(id as u16);
                    list_credit(FULL_IOTA, p, cf)
                }
                None => AwardStatus::New,
            },
            Family::Wpx => {
                let (p, cf) = self.pfx_status(awards::call::prefix_of(c.q.base.call.as_bytes()));
                list_credit(FULL_PFX, p, cf)
            }
            Family::UsaCa | Family::Wwff => AwardStatus::Confirmed,
        }
    }

    /// Evaluate a candidate against the awards that are on: the one flag to
    /// show, how many more apply, and (for a guessed state) how many
    /// possible states are new.
    pub fn evaluate(&self, cand: &Candidate<'_>, on: &On) -> Outcome {
        let c = &cand.c;

        // Count possible-new states for a guessed state.
        let maybe_states = if on.family_on(Family::Was) && !cand.state_sure {
            cand.maybe_states
                .iter()
                .filter(|s| self.state_worked(&s[..]) == Some(false))
                .count()
                .min(u8::MAX as usize) as u8
        } else {
            0
        };

        // Status of each family's basic variant, where it is on.
        let dxcc = self.family_status(c, on, Award::DxccMixed, Family::Dxcc);
        let was = if cand.state_sure {
            self.family_status(c, on, Award::WasMixed, Family::Was)
        } else {
            None
        };
        let zone_new = (on.is_on(Award::Waz) && self.status(c, Award::Waz).is_new_unit())
            || (on.family_on(Family::Wac) && self.wac_new(c, on));

        // Each flag, in priority order.
        let mut present: [(Flag, bool); 12] = [
            (Flag::NewEntity, dxcc.is_some_and(|s| s.is_new_unit())),
            (Flag::NewZone, zone_new),
            (Flag::NewState, was.is_some_and(|s| s.is_new_unit())),
            (
                Flag::NewEntityBandMode,
                dxcc.is_some_and(|s| s.is_new_band_or_mode()),
            ),
            (
                Flag::NewStateBandMode,
                was.is_some_and(|s| s.is_new_band_or_mode()),
            ),
            (Flag::NewGrid, self.grid_new(c, on)),
            (
                Flag::NewIota,
                on.is_on(Award::Iota) && self.status(c, Award::Iota).is_new_unit(),
            ),
            (Flag::NewReference, self.reference_new(c, on)),
            (
                Flag::NewPrefix,
                on.is_on(Award::Wpx) && self.status(c, Award::Wpx).is_new_unit(),
            ),
            (Flag::MaybeState, maybe_states > 0),
            (
                Flag::WorkedNotConfirmed,
                self.any_worked_not_confirmed(c, on),
            ),
            (Flag::WantedCall, cand.wanted),
        ];
        // A guessed state must not raise the sure-state flags.
        if !cand.state_sure {
            present[2].1 = false;
            present[4].1 = false;
        }

        let mut flag = Flag::None;
        let mut count = 0u8;
        for (f, p) in present {
            if p {
                if flag == Flag::None {
                    flag = f;
                } else {
                    count = count.saturating_add(1);
                }
            }
        }
        Outcome {
            flag,
            more: count,
            maybe_states,
        }
    }

    fn family_status(
        &self,
        c: &Contact<'_>,
        on: &On,
        basic: Award,
        family: Family,
    ) -> Option<AwardStatus> {
        if !on.family_on(family) {
            return None;
        }
        let s = self.status(c, basic);
        s.counts().then_some(s)
    }

    fn wac_new(&self, c: &Contact<'_>, on: &On) -> bool {
        [
            Award::WacPhone,
            Award::WacCw,
            Award::WacDigital,
            Award::WacImage,
            Award::WacSat,
        ]
        .iter()
        .any(|&a| on.is_on(a) && self.status(c, a).is_new_unit())
    }

    fn grid_new(&self, c: &Contact<'_>, on: &On) -> bool {
        (on.is_on(Award::Vucc) && self.status(c, Award::Vucc).is_new_unit())
            || (on.is_on(Award::Ffma) && self.status(c, Award::Ffma).is_new_unit())
    }

    fn reference_new(&self, c: &Contact<'_>, on: &On) -> bool {
        [
            Award::PotaHunter,
            Award::PotaActivator,
            Award::SotaChaser,
            Award::SotaActivator,
        ]
        .iter()
        .any(|&a| on.is_on(a) && self.status(c, a).is_new_unit())
    }

    fn any_worked_not_confirmed(&self, c: &Contact<'_>, on: &On) -> bool {
        crate::rule::RULES.iter().any(|r| {
            on.is_on(r.award) && self.status(c, r.award) == AwardStatus::WorkedNotConfirmed
        })
    }
}
