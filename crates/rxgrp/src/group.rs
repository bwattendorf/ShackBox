//! Talk-group / group filters for P25 and NXDN.
//!
//! A [`GroupFilter`] decides whether a decoded P25 or NXDN call passes:
//! a group (talk-group) call passes when ANY is set or the group is in
//! the allowed list; a private (individual) call passes only when it is
//! addressed to our own radio ID. A held call carries a [`Held`] reason.
//!
//! [`NxdnFilter`] wraps a [`GroupFilter`] with an NXDN RAN gate: when a
//! RAN is wanted, a call whose RAN differs is held before the group is
//! even looked at (the RAN is like a colour code: the wrong network is
//! not ours).
//!
//! Group and unit IDs are held as `u32` so one type serves both P25
//! (16-bit talk-groups, 24-bit units) and NXDN (16-bit groups and units).

/// The most allowed groups a filter holds.
pub const MAX_GROUPS: usize = 8;

/// The largest NXDN RAN (6 bits).
pub const NXDN_RAN_MAX: u8 = 63;

/// What a received call is addressed to.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Dest {
    /// A group (talk-group) call: a P25 talk-group or an NXDN group ID.
    Group(u32),
    /// A private (individual) call addressed to one radio's ID.
    Unit(u32),
}

/// Why a call did not pass a filter.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Held {
    /// The group is not in the allowed list (and ANY is off).
    GroupNotAllowed,
    /// A private call addressed to another radio, not ours.
    NotOurUnit,
    /// The call's NXDN RAN is not the one we listen for.
    RanMismatch,
}

impl Held {
    /// A short, fixed reason for the screen.
    pub const fn reason(self) -> &'static str {
        match self {
            Held::GroupNotAllowed => "group not in list",
            Held::NotOurUnit => "private call, not for us",
            Held::RanMismatch => "wrong RAN",
        }
    }
}

/// The result of a filter check.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Decision {
    /// Let the call through.
    Pass,
    /// Hold the call back, with the reason.
    Held(Held),
}

impl Decision {
    /// True when the call passed.
    pub const fn passed(self) -> bool {
        matches!(self, Decision::Pass)
    }

    /// The reason a call was held, or `""` when it passed.
    pub const fn reason(self) -> &'static str {
        match self {
            Decision::Pass => "",
            Decision::Held(h) => h.reason(),
        }
    }
}

/// A P25 / NXDN talk-group filter.
///
/// With ANY off and no groups added, no group call passes; add the
/// groups to hear, or set ANY to pass them all. A private call passes
/// only when it is addressed to the radio ID set with
/// [`set_our_unit`](GroupFilter::set_our_unit); ANY never opens private
/// calls to other radios.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct GroupFilter {
    any: bool,
    groups: [u32; MAX_GROUPS],
    n: usize,
    our_unit: Option<u32>,
}

impl Default for GroupFilter {
    fn default() -> Self {
        Self::new()
    }
}

impl GroupFilter {
    /// An empty filter: ANY off, no groups, no own unit ID.
    pub const fn new() -> Self {
        Self {
            any: false,
            groups: [0; MAX_GROUPS],
            n: 0,
            our_unit: None,
        }
    }

    /// Clear the groups, turn ANY off and forget the own unit ID.
    pub fn reset(&mut self) {
        *self = Self::new();
    }

    /// Turn the ANY switch on or off. With ANY on, every group call
    /// passes; private calls still only pass when addressed to us.
    pub fn set_any(&mut self, on: bool) {
        self.any = on;
    }

    /// Whether ANY is on.
    pub const fn is_any(&self) -> bool {
        self.any
    }

    /// Set (or clear, with `None`) our own radio ID. A private call
    /// addressed to this ID passes; every other private call is held.
    pub fn set_our_unit(&mut self, id: Option<u32>) {
        self.our_unit = id;
    }

    /// Our own radio ID, if set.
    pub const fn our_unit(&self) -> Option<u32> {
        self.our_unit
    }

    /// How many groups are in the allowed list.
    pub const fn len(&self) -> usize {
        self.n
    }

    /// Whether the allowed list is empty.
    pub const fn is_empty(&self) -> bool {
        self.n == 0
    }

    /// Add a group to the allowed list. Returns `false` (and changes
    /// nothing) when the list is full or already holds that group.
    pub fn add_group(&mut self, g: u32) -> bool {
        if self.n >= MAX_GROUPS || self.contains(g) {
            return false;
        }
        match self.groups.get_mut(self.n) {
            Some(slot) => {
                *slot = g;
                self.n += 1;
                true
            }
            None => false,
        }
    }

    /// Whether the allowed list holds this group.
    pub fn contains(&self, g: u32) -> bool {
        let mut i = 0;
        while i < self.n {
            if let Some(&v) = self.groups.get(i) {
                if v == g {
                    return true;
                }
            }
            i += 1;
        }
        false
    }

    /// The `i`th group in the allowed list, or `None` past the end.
    pub fn group(&self, i: usize) -> Option<u32> {
        if i < self.n {
            self.groups.get(i).copied()
        } else {
            None
        }
    }

    /// Decide whether a decoded call passes.
    pub fn check(&self, dest: Dest) -> Decision {
        match dest {
            Dest::Group(g) => {
                if self.any || self.contains(g) {
                    Decision::Pass
                } else {
                    Decision::Held(Held::GroupNotAllowed)
                }
            }
            Dest::Unit(u) => {
                if self.our_unit == Some(u) {
                    Decision::Pass
                } else {
                    Decision::Held(Held::NotOurUnit)
                }
            }
        }
    }
}

/// An NXDN filter: a [`GroupFilter`] plus a RAN gate.
///
/// When a RAN is wanted, a call whose RAN differs is held with
/// [`Held::RanMismatch`] before the group is checked. With no wanted RAN,
/// any RAN is accepted and only the group filter decides.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct NxdnFilter {
    /// The talk-group / unit rules.
    pub groups: GroupFilter,
    want_ran: Option<u8>,
}

impl Default for NxdnFilter {
    fn default() -> Self {
        Self::new()
    }
}

impl NxdnFilter {
    /// An empty NXDN filter: any RAN, ANY off, no groups, no own unit ID.
    pub const fn new() -> Self {
        Self {
            groups: GroupFilter::new(),
            want_ran: None,
        }
    }

    /// Clear everything, including the wanted RAN.
    pub fn reset(&mut self) {
        *self = Self::new();
    }

    /// Set the RAN to listen for. `None` accepts any RAN. A RAN above
    /// [`NXDN_RAN_MAX`] is rejected: the call returns `false` and the
    /// wanted RAN is left unchanged.
    pub fn set_ran(&mut self, ran: Option<u8>) -> bool {
        if let Some(r) = ran {
            if r > NXDN_RAN_MAX {
                return false;
            }
        }
        self.want_ran = ran;
        true
    }

    /// The RAN we listen for, or `None` for any.
    pub const fn ran(&self) -> Option<u8> {
        self.want_ran
    }

    /// Decide whether a decoded NXDN call passes. The RAN is checked
    /// first; then the group / unit rules.
    pub fn check(&self, ran: u8, dest: Dest) -> Decision {
        if let Some(want) = self.want_ran {
            if ran != want {
                return Decision::Held(Held::RanMismatch);
            }
        }
        self.groups.check(dest)
    }
}
