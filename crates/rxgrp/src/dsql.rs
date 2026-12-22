//! D-STAR digital call-sign squelch (DSQL).
//!
//! DSQL opens the receiver's audio only for a transmission addressed to
//! our own call sign: that is, one whose header UR CALL matches the call
//! we set. A CQ call (`CQCQCQ`) does not open it unless
//! [`set_open_on_cq`](Dsql::set_open_on_cq) is turned on, and every other
//! destination is held. With DSQL off, every signal passes (plain
//! receive).
//!
//! The decision reads the D-STAR header's call fields through the
//! `dstar-dr` crate. A header carries RPT1, RPT2, UR and the sender's MY
//! call; call-sign squelch keys on UR (who the call is addressed to). The
//! other fields are available on the [`dstar_dr::Heard`] a caller passes
//! and are kept for display and logging, but they do not gate the audio.
//!
//! Comparison ignores letter case and trailing spaces, so a call set as
//! `"w1abc"` matches a header UR of `"W1ABC   "`.

use dstar_dr::{call8, Call};

/// Why DSQL held a signal.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DsqlHeld {
    /// The signal is not addressed to our call sign.
    NotForUs,
}

impl DsqlHeld {
    /// A short, fixed reason for the screen.
    pub const fn reason(self) -> &'static str {
        match self {
            DsqlHeld::NotForUs => "not addressed to our call",
        }
    }
}

/// The result of a DSQL check.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DsqlDecision {
    /// Open the audio.
    Pass,
    /// Hold the audio, with the reason.
    Held(DsqlHeld),
}

impl DsqlDecision {
    /// True when the audio opens.
    pub const fn passed(self) -> bool {
        matches!(self, DsqlDecision::Pass)
    }

    /// The reason the audio was held, or `""` when it opened.
    pub const fn reason(self) -> &'static str {
        match self {
            DsqlDecision::Pass => "",
            DsqlDecision::Held(h) => h.reason(),
        }
    }
}

/// D-STAR call-sign squelch.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Dsql {
    my: Call,
    my_set: bool,
    on: bool,
    open_on_cq: bool,
}

impl Default for Dsql {
    fn default() -> Self {
        Self::new()
    }
}

impl Dsql {
    /// DSQL off, no call set.
    pub const fn new() -> Self {
        Self {
            my: [b' '; 8],
            my_set: false,
            on: false,
            open_on_cq: false,
        }
    }

    /// Clear everything (DSQL off, call forgotten).
    pub fn reset(&mut self) {
        *self = Self::new();
    }

    /// Set our own call sign. Returns `false` (and changes nothing) when
    /// the call is empty or has a character a D-STAR call field cannot
    /// hold.
    pub fn set_my(&mut self, call: &[u8]) -> bool {
        match call8(call) {
            Some(c) => {
                self.my = c;
                self.my_set = true;
                true
            }
            None => false,
        }
    }

    /// Our own call sign as an 8-character field, if set.
    pub const fn my(&self) -> Option<Call> {
        if self.my_set {
            Some(self.my)
        } else {
            None
        }
    }

    /// Turn DSQL on or off. Off means plain receive: every signal passes.
    pub fn set_on(&mut self, on: bool) {
        self.on = on;
    }

    /// Whether DSQL is on.
    pub const fn is_on(&self) -> bool {
        self.on
    }

    /// Also open the audio for a CQ call (`CQCQCQ`) when DSQL is on.
    pub fn set_open_on_cq(&mut self, on: bool) {
        self.open_on_cq = on;
    }

    /// Whether a CQ call opens the audio.
    pub const fn opens_on_cq(&self) -> bool {
        self.open_on_cq
    }

    /// Decide from a received header's UR CALL field.
    pub fn check_ur(&self, ur: &Call) -> DsqlDecision {
        if !self.on {
            return DsqlDecision::Pass;
        }
        // With DSQL on but no call set, nothing can be addressed to us.
        if self.my_set && same_call(ur, &self.my) {
            return DsqlDecision::Pass;
        }
        if self.open_on_cq && is_cq(ur) {
            return DsqlDecision::Pass;
        }
        DsqlDecision::Held(DsqlHeld::NotForUs)
    }

    /// Decide from a parsed D-STAR header. Only the header's UR CALL
    /// gates call-sign squelch.
    pub fn check(&self, heard: &dstar_dr::Heard) -> DsqlDecision {
        self.check_ur(&heard.route.ur)
    }
}

/// True when two call fields are the same call, ignoring letter case and
/// trailing spaces.
fn same_call(a: &Call, b: &Call) -> bool {
    norm(a) == norm(b)
}

/// True when a call field is `CQCQCQ`, ignoring case and trailing spaces.
fn is_cq(c: &Call) -> bool {
    norm(c) == *b"CQCQCQ\0\0"
}

/// Upper-case the field and blank the trailing spaces to NUL so two
/// fields compare equal when they hold the same call padded differently.
fn norm(c: &Call) -> [u8; 8] {
    let mut out = [0u8; 8];
    // Find the last non-space byte.
    let mut end = 0usize;
    let mut i = 0usize;
    while i < 8 {
        if let Some(&b) = c.get(i) {
            if b != b' ' {
                end = i + 1;
            }
        }
        i += 1;
    }
    let mut j = 0usize;
    while j < end {
        if let (Some(dst), Some(&src)) = (out.get_mut(j), c.get(j)) {
            *dst = src.to_ascii_uppercase();
        }
        j += 1;
    }
    out
}
