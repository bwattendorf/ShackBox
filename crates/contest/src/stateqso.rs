//! The common US state-QSO-party format.
//!
//! State QSO parties differ in their details, but most share a shape: the
//! sponsoring state's stations (in-state) send a signal report and their
//! county; everyone else (out-of-state) sends a report and their US state,
//! Canadian province, or "DX". This module is that common shape, with the
//! parts that vary (the Cabrillo name, the county list, the points, and how
//! multipliers are counted) left to a [`Party`] the caller fills in.
//!
//! Where the public rules of parties disagree, the plain, common reading is
//! taken and noted in docs/cloud/contest-more.md:
//! - Points: 1 for phone, 2 for CW and digital (a very common choice; some
//!   parties use other values, so [`Party::points`] is the caller's).
//! - Multipliers: an out-of-state entrant counts the sponsor-state counties
//!   worked; an in-state entrant counts US states, Canadian provinces, "DX"
//!   (as a single multiplier), and the sponsor's counties. Counted once for
//!   the contest by default ([`Party::mult_scope`]); some parties count per
//!   band.
//! - Each station once per band per mode by default ([`Party::dupe`]).
//!
//! County abbreviations vary by state and are not shipped; the caller gives
//! the sponsor state's county list. US state (all 50 plus DC) and Canadian
//! province abbreviations are built in.

use crate::{tokens, ContestLog, Entry, Kind, Points, Rules, Scope};

/// What a received location token is.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Loc<'a> {
    /// A county of the sponsoring state (from [`Party::counties`]).
    County(&'a [u8]),
    /// A US state (any of the 50) or DC.
    State(&'a [u8]),
    /// A Canadian province or territory.
    Province(&'a [u8]),
    /// "DX": any other country.
    Dx,
    /// Not a county, state, province or "DX".
    Invalid,
}

/// All 50 US states and DC (upper case).
pub fn is_us_state(t: &[u8]) -> bool {
    const S: &[&[u8]] = &[
        b"AL", b"AK", b"AZ", b"AR", b"CA", b"CO", b"CT", b"DE", b"FL", b"GA", b"HI", b"ID", b"IL",
        b"IN", b"IA", b"KS", b"KY", b"LA", b"ME", b"MD", b"MA", b"MI", b"MN", b"MS", b"MO", b"MT",
        b"NE", b"NV", b"NH", b"NJ", b"NM", b"NY", b"NC", b"ND", b"OH", b"OK", b"OR", b"PA", b"RI",
        b"SC", b"SD", b"TN", b"TX", b"UT", b"VT", b"VA", b"WA", b"WV", b"WI", b"WY", b"DC",
    ];
    S.contains(&t)
}

/// Canadian provinces and territories (upper case).
pub fn is_ve_province(t: &[u8]) -> bool {
    const S: &[&[u8]] = &[
        b"AB", b"BC", b"MB", b"NB", b"NL", b"NS", b"NT", b"NU", b"ON", b"PE", b"QC", b"SK", b"YT",
    ];
    S.contains(&t)
}

/// A state QSO party, as one entrant logs it.
#[derive(Clone, Copy, Debug)]
pub struct Party<'a> {
    /// The Cabrillo CONTEST name, e.g. "XX-QSO-PARTY".
    pub contest: &'a str,
    /// True if the entrant is in the sponsoring state.
    pub in_state: bool,
    /// The sponsoring state's county abbreviations (upper case).
    pub counties: &'a [&'a [u8]],
    /// Points by kind of mode.
    pub points: Points,
    /// How a new multiplier is counted.
    pub mult_scope: Scope,
    /// The dupe rule.
    pub dupe: Scope,
}

/// A party with the common defaults: phone 1 / CW 2 / digital 2 points,
/// multipliers once for the contest, each station once per band per mode.
pub fn party<'a>(contest: &'a str, in_state: bool, counties: &'a [&'a [u8]]) -> Party<'a> {
    Party {
        contest,
        in_state,
        counties,
        points: Points {
            cw: 2,
            phone: 1,
            data: 2,
        },
        mult_scope: Scope::Once,
        dupe: Scope::PerBandMode,
    }
}

impl<'a> Party<'a> {
    /// Classify a received location token (upper case): a county first, then
    /// "DX", a US state, a Canadian province, else invalid.
    pub fn classify<'t>(&self, t: &'t [u8]) -> Loc<'t> {
        if self.counties.contains(&t) {
            Loc::County(t)
        } else if t == b"DX" {
            Loc::Dx
        } else if is_us_state(t) {
            Loc::State(t)
        } else if is_ve_province(t) {
            Loc::Province(t)
        } else {
            Loc::Invalid
        }
    }

    /// The location field of a received exchange (its second token), or
    /// empty.
    fn loc_token(e: &Entry) -> &[u8] {
        tokens(e.rcvd.as_bytes()).nth(1).unwrap_or(b"")
    }

    /// Is a received exchange (a signal report then a location) well formed:
    /// a report and a location that classifies to something real?
    pub fn exchange_ok(&self, rcvd: &[u8]) -> bool {
        let mut it = tokens(rcvd);
        let rst = it.next();
        let loc = it.next();
        let extra = it.next();
        match (rst, loc, extra) {
            (Some(r), Some(l), None) => Kind::Rst.accepts(r) && self.classify(l) != Loc::Invalid,
            _ => false,
        }
    }

    /// The generic log rules: a report and a location (checked loosely here;
    /// use [`exchange_ok`](Party::exchange_ok) for the strict check), the
    /// party's dupe rule and points, no in-log multiplier (multipliers are
    /// counted with [`count_mults`](Party::count_mults) because a party can
    /// have several kinds at once).
    pub fn rules(&self) -> Rules {
        Rules::fixed(
            self.contest,
            &[Kind::Rst, Kind::Any],
            self.dupe,
            self.points,
            None,
        )
    }

    /// The multiplier a received location adds for this entrant, as a
    /// `(kind, value)` pair, or `None` if it adds none. An out-of-state
    /// entrant counts only the sponsor's counties; an in-state entrant
    /// counts states, provinces, "DX" (once) and counties.
    fn mult_of<'e>(&self, loc: Loc<'e>) -> Option<(u8, &'e [u8])> {
        match loc {
            Loc::County(c) => Some((0, c)),
            Loc::State(s) if self.in_state => Some((1, s)),
            Loc::Province(p) if self.in_state => Some((2, p)),
            Loc::Dx if self.in_state => Some((3, b"DX")),
            _ => None,
        }
    }

    /// Count the distinct multipliers in `log`, over its contacts that count
    /// (not dupes). `O(n^2)`, no allocation.
    pub fn count_mults<const N: usize>(&self, log: &ContestLog<N>) -> u32 {
        let mut n = 0;
        for i in 0..log.len() {
            let Some((ei, oi)) = log.get(i) else { continue };
            if !oi.counts() {
                continue;
            }
            let Some(mi) = self.mult_of(self.classify(Self::loc_token(ei))) else {
                continue;
            };
            let mut seen = false;
            for j in 0..i {
                let Some((ej, oj)) = log.get(j) else { continue };
                if !oj.counts() {
                    continue;
                }
                let Some(mj) = self.mult_of(self.classify(Self::loc_token(ej))) else {
                    continue;
                };
                if mj == mi && self.same_mult_scope(ei, ej) {
                    seen = true;
                    break;
                }
            }
            if !seen {
                n += 1;
            }
        }
        n
    }

    fn same_mult_scope(&self, a: &Entry, b: &Entry) -> bool {
        match self.mult_scope {
            Scope::Once => true,
            Scope::PerBand => a.band == b.band,
            Scope::PerBandMode => a.band == b.band && a.group() == b.group(),
        }
    }

    /// The claimed score: QSO points from the log times the multipliers.
    pub fn score<const N: usize>(&self, log: &ContestLog<N>) -> u32 {
        log.qso_points().saturating_mul(self.count_mults(log))
    }
}
