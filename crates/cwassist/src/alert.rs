//! Alerts: a wanted call decoded, or a decoded call that would be a new
//! one for the awards.
//!
//! The operator keeps a short list of wanted calls (a DXpedition, a
//! friend). Each decoded call is passed to [`Alerts::heard`]; it returns
//! an [`Alert`] the first time a wanted call is heard, and again only
//! after that call has gone unheard for [`Alerts::quiet_ms`] (so a station
//! calling CQ for ten minutes gives one alert, not a hundred). A call that
//! is not wanted gives an alert when the [`NewOne`] hook says it would be
//! new (by default a new DXCC entity), with the same quiet rule.
//!
//! An alert only informs: it never tunes, keys or logs anything.

use crate::{Call, CALL_MAX};
use awards::table::PrefixTable;
use awards::tracker::{Awards, Candidate};

/// Wanted calls kept.
pub const WANTED: usize = 16;
/// Other calls remembered for the quiet rule.
pub const RECENT: usize = 32;
/// Default quiet time before a call can alert again, ms (two minutes).
pub const QUIET_MS: u32 = 120_000;

/// Answers "would this call be a new one?" with the `NEW_*` bits of
/// `awards::tracker` (0 = nothing new).
pub trait NewOne {
    fn new_bits(&self, call: &[u8], band: Option<usize>) -> u32;
}

/// No award check: only wanted calls alert.
pub struct NoAwards;

impl NewOne for NoAwards {
    fn new_bits(&self, _call: &[u8], _band: Option<usize>) -> u32 {
        0
    }
}

/// The award tracker and the operator's prefix table as a [`NewOne`].
/// With no table no entity is known, so nothing is new.
pub struct AwardsCheck<'a, const V: usize, const P: usize, const S: usize, const A: usize> {
    pub awards: &'a Awards<V, P, S, A>,
    pub table: Option<&'a PrefixTable<'a>>,
}

impl<const V: usize, const P: usize, const S: usize, const A: usize> NewOne
    for AwardsCheck<'_, V, P, S, A>
{
    fn new_bits(&self, call: &[u8], band: Option<usize>) -> u32 {
        let c = Candidate {
            call,
            band,
            ..Candidate::default()
        };
        self.awards.new_one(&c, self.table)
    }
}

/// Why a wanted call was refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum WantError {
    /// Not a plausible callsign.
    NotACall,
    /// The list is full.
    Full,
}

/// What raised an alert.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Why {
    /// A call on the wanted list.
    Wanted,
    /// A new one: the `NEW_*` bits that matched the alert mask.
    New(u32),
}

/// An alert to show.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Alert {
    pub call: Call,
    pub freq_hz: u32,
    pub t_ms: u32,
    pub why: Why,
}

#[derive(Clone, Copy, Default)]
struct Seen {
    call: Call,
    last_ms: u32,
}

/// The wanted list and the alert state.
pub struct Alerts {
    wanted: [Seen; WANTED],
    /// Has a wanted entry ever been heard (its `last_ms` is valid)?
    heard_mask: u32,
    n_wanted: usize,
    recent: [Seen; RECENT],
    n_recent: usize,
    /// Quiet time before a call alerts again, ms.
    pub quiet_ms: u32,
    /// Which `NEW_*` bits raise an alert (default: a new DXCC entity).
    pub new_mask: u32,
}

impl Default for Alerts {
    fn default() -> Self {
        Self::new()
    }
}

impl Alerts {
    pub const fn new() -> Self {
        const E: Seen = Seen {
            call: Call {
                b: [0; CALL_MAX],
                n: 0,
            },
            last_ms: 0,
        };
        Alerts {
            wanted: [E; WANTED],
            heard_mask: 0,
            n_wanted: 0,
            recent: [E; RECENT],
            n_recent: 0,
            quiet_ms: QUIET_MS,
            new_mask: awards::tracker::NEW_DXCC,
        }
    }

    /// Add a wanted call (adding one already there is fine).
    pub fn want(&mut self, word: &[u8]) -> Result<(), WantError> {
        let c = Call::new(word).ok_or(WantError::NotACall)?;
        if self.is_wanted(&c) {
            return Ok(());
        }
        let slot = self.wanted.get_mut(self.n_wanted).ok_or(WantError::Full)?;
        *slot = Seen {
            call: c,
            last_ms: 0,
        };
        self.heard_mask &= !(1u32 << self.n_wanted);
        self.n_wanted += 1;
        Ok(())
    }

    /// Remove a wanted call; was it there?
    pub fn unwant(&mut self, word: &[u8]) -> bool {
        let Some(c) = Call::new(word) else {
            return false;
        };
        let Some(i) = self.wanted_index(&c) else {
            return false;
        };
        // Shift the rest down, keeping their heard bits with them.
        self.wanted.copy_within(i + 1..self.n_wanted, i);
        let below = self.heard_mask & ((1u32 << i) - 1);
        let above = (self.heard_mask >> (i + 1)) << i;
        self.n_wanted -= 1;
        self.heard_mask = (below | above) & ((1u32 << self.n_wanted) - 1);
        true
    }

    /// Empty the wanted list.
    pub fn clear_wanted(&mut self) {
        self.n_wanted = 0;
        self.heard_mask = 0;
    }

    /// The wanted calls.
    pub fn wanted(&self) -> impl Iterator<Item = &Call> {
        self.wanted.iter().take(self.n_wanted).map(|s| &s.call)
    }

    pub fn is_wanted(&self, c: &Call) -> bool {
        self.wanted_index(c).is_some()
    }

    fn wanted_index(&self, c: &Call) -> Option<usize> {
        self.wanted
            .iter()
            .take(self.n_wanted)
            .position(|s| s.call == *c)
    }

    /// Is wanted call `word` being heard now (decoded within the quiet
    /// time before `now_ms`)? For a blinking marker on the screen.
    pub fn live(&self, word: &[u8], now_ms: u32) -> bool {
        let Some(c) = Call::new(word) else {
            return false;
        };
        let Some(i) = self.wanted_index(&c) else {
            return false;
        };
        self.heard_mask >> i & 1 == 1
            && self
                .wanted
                .get(i)
                .is_some_and(|s| now_ms.wrapping_sub(s.last_ms) < self.quiet_ms)
    }

    /// A call was decoded at `freq_hz` (time `t_ms`, increasing). The
    /// alert to show, if any. `band` is the award band slot
    /// (`awards::band::index`) for the new-one check.
    pub fn heard(
        &mut self,
        word: &[u8],
        freq_hz: u32,
        t_ms: u32,
        band: Option<usize>,
        check: &impl NewOne,
    ) -> Option<Alert> {
        let call = Call::new(word)?;
        let quiet = self.quiet_ms;
        if let Some(i) = self.wanted_index(&call) {
            let was_heard = self.heard_mask >> i & 1 == 1;
            let s = self.wanted.get_mut(i)?;
            let fresh = !was_heard || t_ms.wrapping_sub(s.last_ms) >= quiet;
            s.last_ms = t_ms;
            self.heard_mask |= 1 << i;
            return fresh.then_some(Alert {
                call,
                freq_hz,
                t_ms,
                why: Why::Wanted,
            });
        }
        let bits = check.new_bits(call.as_bytes(), band) & self.new_mask;
        if bits == 0 {
            return None;
        }
        let fresh = match self
            .recent
            .iter()
            .take(self.n_recent)
            .position(|s| s.call == call)
        {
            Some(i) => {
                let s = self.recent.get_mut(i)?;
                let f = t_ms.wrapping_sub(s.last_ms) >= quiet;
                s.last_ms = t_ms;
                f
            }
            None => {
                self.remember(call, t_ms);
                true
            }
        };
        fresh.then_some(Alert {
            call,
            freq_hz,
            t_ms,
            why: Why::New(bits),
        })
    }

    /// Remember a new-one call, replacing the one heard longest ago when
    /// the list is full.
    fn remember(&mut self, call: Call, t_ms: u32) {
        let i = if self.n_recent < RECENT {
            self.n_recent += 1;
            self.n_recent - 1
        } else {
            self.recent
                .iter()
                .enumerate()
                .max_by_key(|(_, s)| t_ms.wrapping_sub(s.last_ms))
                .map_or(0, |(i, _)| i)
        };
        if let Some(s) = self.recent.get_mut(i) {
            *s = Seen {
                call,
                last_ms: t_ms,
            };
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use awards::table::{Entity, Key};
    use awards::tracker::{RadioAwards, NEW_DXCC, NEW_ZONE};
    use awards::AwardQso;

    #[test]
    fn a_wanted_call_alerts_once_while_heard_and_again_after_quiet() {
        let mut a = Alerts::new();
        a.want(b"k1abc").unwrap();
        let t0 = 1_000;
        let first = a.heard(b"K1ABC", 7_025_100, t0, None, &NoAwards).unwrap();
        assert_eq!(first.why, Why::Wanted);
        assert_eq!(first.freq_hz, 7_025_100);
        assert_eq!(first.call.as_str(), "K1ABC");
        // Heard again and again within the quiet time: no new alert.
        for k in 1..20 {
            assert_eq!(
                a.heard(b"K1ABC/P", 7_025_100, t0 + k * 5_000, None, &NoAwards),
                None
            );
        }
        assert!(a.live(b"K1ABC", t0 + 100_000));
        let last = t0 + 19 * 5_000;
        assert!(!a.live(b"K1ABC", last + QUIET_MS));
        assert!(a
            .heard(b"K1ABC", 7_026_000, last + QUIET_MS, None, &NoAwards)
            .is_some());
    }

    #[test]
    fn a_call_that_is_not_wanted_gives_nothing_without_the_hook() {
        let mut a = Alerts::new();
        a.want(b"K1ABC").unwrap();
        assert_eq!(a.heard(b"N0CALL", 1, 1, None, &NoAwards), None);
        assert_eq!(a.heard(b"5NN", 1, 1, None, &NoAwards), None);
        assert!(
            !a.live(b"K1ABC", 0),
            "never heard is not live, even at time 0"
        );
    }

    #[test]
    fn wanted_list_refuses_junk_and_overflow_and_removes() {
        let mut a = Alerts::new();
        assert_eq!(a.want(b"599"), Err(WantError::NotACall));
        for i in 0..WANTED {
            let call = format!("K{}AB", i % 10).into_bytes();
            let mut c = call.clone();
            c.push(b'A' + i as u8);
            a.want(&c).unwrap();
        }
        assert_eq!(a.want(b"N0CALL"), Err(WantError::Full));
        assert_eq!(a.want(b"K0ABA"), Ok(()), "already there is fine when full");
        assert!(a.unwant(b"K0ABA"));
        assert!(!a.unwant(b"K0ABA"));
        assert_eq!(a.wanted().count(), WANTED - 1);
        a.want(b"N0CALL").unwrap();
        a.clear_wanted();
        assert_eq!(a.wanted().count(), 0);
        assert_eq!(a.heard(b"N0CALL", 1, 1, None, &NoAwards), None);
    }

    #[test]
    fn removing_a_wanted_call_keeps_the_others_state() {
        let mut a = Alerts::new();
        a.want(b"K1ABC").unwrap();
        a.want(b"N0CALL").unwrap();
        assert!(a.heard(b"N0CALL", 1, 10, None, &NoAwards).is_some());
        assert!(a.unwant(b"K1ABC"));
        // N0CALL moved down a place and is still being heard: no repeat.
        assert!(a.live(b"N0CALL", 20));
        assert_eq!(a.heard(b"N0CALL", 1, 20, None, &NoAwards), None);
        // A call added after is new, not "heard" by inheritance.
        a.want(b"K1ABC").unwrap();
        assert!(!a.live(b"K1ABC", 20));
        assert!(a.heard(b"K1ABC", 1, 30, None, &NoAwards).is_some());
    }

    struct Fixed(u32);
    impl NewOne for Fixed {
        fn new_bits(&self, _c: &[u8], _b: Option<usize>) -> u32 {
            self.0
        }
    }

    #[test]
    fn new_ones_alert_by_mask_with_the_quiet_rule() {
        let mut a = Alerts::new();
        // A new zone only does not alert with the default mask.
        assert_eq!(a.heard(b"K1ABC", 1, 1, None, &Fixed(NEW_ZONE)), None);
        let al = a
            .heard(b"K1ABC", 1, 2, None, &Fixed(NEW_DXCC | NEW_ZONE))
            .unwrap();
        assert_eq!(al.why, Why::New(NEW_DXCC));
        assert_eq!(a.heard(b"K1ABC", 1, 3, None, &Fixed(NEW_DXCC)), None);
        assert!(a
            .heard(b"K1ABC", 1, 3 + QUIET_MS, None, &Fixed(NEW_DXCC))
            .is_some());
        a.new_mask = NEW_ZONE;
        assert!(a.heard(b"N0CALL", 1, 4, None, &Fixed(NEW_ZONE)).is_some());
    }

    #[test]
    fn the_recent_list_forgets_the_oldest_when_full() {
        let mut a = Alerts::new();
        let calls: Vec<Vec<u8>> = (0..=RECENT)
            .map(|i| format!("K{}A{}", i % 10, (b'A' + (i / 10) as u8) as char).into_bytes())
            .collect();
        for (t, c) in calls.iter().enumerate() {
            assert!(
                a.heard(c, 1, t as u32, None, &Fixed(NEW_DXCC)).is_some(),
                "{:?}",
                c
            );
        }
        // The first was pushed out, so it alerts again; the last does not.
        assert!(a.heard(&calls[0], 1, 100, None, &Fixed(NEW_DXCC)).is_some());
        assert_eq!(
            a.heard(&calls[RECENT], 1, 101, None, &Fixed(NEW_DXCC)),
            None
        );
    }

    #[test]
    fn the_award_tracker_flags_a_new_entity_through_the_hook() {
        // A made-up two-entity table: K/N/W as 291, VE as 1.
        let text = b"E 291 NA 5 8 Testland\nP K N W\nE 1 NA 5 9 Otherland\nP VE\n";
        let (ne, nk) = PrefixTable::count(text);
        let mut ents = vec![Entity::default(); ne];
        let mut keys = vec![Key::default(); nk];
        let table = PrefixTable::load(text, &mut ents, &mut keys).unwrap();
        let mut aw = RadioAwards::new();
        let mut q = AwardQso::new();
        q.base.call.set(b"K1ABC");
        q.base.date = 20261220;
        q.base.time = 1200;
        q.base.set_freq(7_025_000);
        q.base.mode.set(b"CW");
        aw.add(&q, Some(&table));
        let check = AwardsCheck {
            awards: &aw,
            table: Some(&table),
        };
        let mut a = Alerts::new();
        // Same entity as a worked one: nothing; another entity: alert.
        assert_eq!(a.heard(b"N0CALL", 1, 1, None, &check), None);
        let al = a.heard(b"VE3ABC", 1, 2, None, &check).unwrap();
        assert_eq!(al.why, Why::New(NEW_DXCC));
        // No table: nothing is known, nothing alerts.
        let none = AwardsCheck {
            awards: &aw,
            table: None,
        };
        assert_eq!(Alerts::new().heard(b"VE3ABC", 1, 2, None, &none), None);
    }
}
