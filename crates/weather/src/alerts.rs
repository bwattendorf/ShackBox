//! Active NWS alerts for a point (`/alerts/active?point={lat},{lon}`),
//! kept most important first so the page can show them at the top in red.
//!
//! Order: severity (Extreme, Severe, Moderate, Minor, Unknown), then
//! urgency (Immediate, Expected, Future, Past, Unknown), then certainty
//! (Observed, Likely, Possible, Unlikely, Unknown), then the earliest
//! onset. Only `status` Actual is kept (no Test, Exercise, System or
//! Draft messages) and `messageType` Cancel is dropped. When more alerts
//! come than fit, the least important are left out and counted.

use crate::nws::Error;
use crate::text::Text;
use crate::time::parse_iso;
use hamclock::jscan::{Elems, Members, Val};

fn rank(v: Option<&[u8]>, names: &[&[u8]]) -> u8 {
    // Unknown (or missing) sorts after every known value.
    v.and_then(|v| names.iter().position(|n| *n == v))
        .and_then(|i| u8::try_from(i).ok())
        .unwrap_or(u8::try_from(names.len()).unwrap_or(u8::MAX))
}

/// CAP severity, most severe first.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord, Default)]
pub enum Severity {
    Extreme = 0,
    Severe = 1,
    Moderate = 2,
    Minor = 3,
    #[default]
    Unknown = 4,
}

impl Severity {
    pub fn from_code(c: u8) -> Severity {
        match c {
            0 => Severity::Extreme,
            1 => Severity::Severe,
            2 => Severity::Moderate,
            3 => Severity::Minor,
            _ => Severity::Unknown,
        }
    }

    fn parse(s: Option<&[u8]>) -> Severity {
        Severity::from_code(rank(s, &[b"Extreme", b"Severe", b"Moderate", b"Minor"]))
    }

    /// Shown in red (the page's rule): Extreme, Severe or Moderate.
    pub fn is_red(self) -> bool {
        self <= Severity::Moderate
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Alert {
    pub severity: Severity,
    /// 0 Immediate, 1 Expected, 2 Future, 3 Past, 4 Unknown.
    pub urgency: u8,
    /// 0 Observed, 1 Likely, 2 Possible, 3 Unlikely, 4 Unknown.
    pub certainty: u8,
    /// Times (0 if not given).
    pub onset: u32,
    pub ends: u32,
    pub expires: u32,
    /// `Winter Storm Warning`.
    pub event: Text<40>,
    /// The NWS headline (`Winter Storm Warning issued December 20 at ...`).
    pub headline: Text<96>,
}

impl Alert {
    fn key(&self) -> (Severity, u8, u8, u32) {
        (
            self.severity,
            self.urgency,
            self.certainty,
            if self.onset == 0 {
                u32::MAX
            } else {
                self.onset
            },
        )
    }

    /// Still in force at `now` (no end time given counts as in force).
    pub fn active(&self, now: u32) -> bool {
        let end = if self.ends != 0 {
            self.ends
        } else {
            self.expires
        };
        end == 0 || now < end
    }
}

fn parse_alert(o: &[u8]) -> Option<Alert> {
    let p = match Members::get(o, b"properties") {
        Some(Val::Obj(p)) => p,
        _ => o,
    };
    let s = |k: &[u8]| Members::get(p, k).and_then(Val::str);
    if s(b"status").is_some_and(|v| v != b"Actual") || s(b"messageType") == Some(b"Cancel") {
        return None;
    }
    let event = s(b"event")?;
    let t = |k: &[u8]| s(k).and_then(parse_iso).unwrap_or(0);
    Some(Alert {
        severity: Severity::parse(s(b"severity")),
        urgency: rank(
            s(b"urgency"),
            &[b"Immediate", b"Expected", b"Future", b"Past"],
        ),
        certainty: rank(
            s(b"certainty"),
            &[b"Observed", b"Likely", b"Possible", b"Unlikely"],
        ),
        onset: if t(b"onset") != 0 {
            t(b"onset")
        } else {
            t(b"effective")
        },
        ends: t(b"ends"),
        expires: t(b"expires"),
        event: Text::from_json(event),
        headline: s(b"headline").map(Text::from_json).unwrap_or_default(),
    })
}

/// Up to `N` alerts, most important first.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Alerts<const N: usize> {
    pub n: u8,
    /// How many were in the answer and kept out for lack of room.
    pub dropped: u16,
    pub list: [Alert; N],
}

impl<const N: usize> Default for Alerts<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Alerts<N> {
    pub const fn new() -> Self {
        Alerts {
            n: 0,
            dropped: 0,
            list: [Alert {
                severity: Severity::Unknown,
                urgency: 4,
                certainty: 4,
                onset: 0,
                ends: 0,
                expires: 0,
                event: Text::new(),
                headline: Text::new(),
            }; N],
        }
    }

    pub fn as_slice(&self) -> &[Alert] {
        self.list.get(..usize::from(self.n)).unwrap_or(&[])
    }

    /// Insert in order; when full, the least important one is dropped.
    pub fn insert(&mut self, a: Alert) {
        let n = usize::from(self.n);
        let pos = self
            .as_slice()
            .iter()
            .position(|x| a.key() < x.key())
            .unwrap_or(n);
        if pos >= N {
            self.dropped = self.dropped.saturating_add(1);
            return;
        }
        if n == N {
            self.dropped = self.dropped.saturating_add(1);
        }
        let last = n.min(N.saturating_sub(1));
        // Shift [pos, last) right by one.
        let mut i = last;
        while i > pos {
            if let (Some(&prev), Some(_)) = (self.list.get(i - 1), self.list.get(i)) {
                if let Some(slot) = self.list.get_mut(i) {
                    *slot = prev;
                }
            }
            i -= 1;
        }
        if let Some(slot) = self.list.get_mut(pos) {
            *slot = a;
        }
        if n < N {
            self.n += 1;
        }
    }

    /// Read an `/alerts/active` answer (a FeatureCollection, or JSON-LD
    /// with `@graph`) into `self`, replacing what was there. On an error
    /// `self` is left as it was. No alerts is a good answer (empty list).
    pub fn parse_into(&mut self, body: &[u8]) -> Result<(), Error> {
        let mut m = Members::new(body);
        let mut list = None;
        let mut status = None;
        let mut title = false;
        for (k, v) in m.by_ref() {
            match (k, v) {
                (b"features" | b"@graph", Val::Arr(a)) => list = Some(a),
                (b"status", v) => status = v.scaled(0),
                (b"title", Val::Str(_)) => title = true,
                _ => {}
            }
        }
        if m.failed {
            return Err(Error::NotJson);
        }
        let Some(list) = list else {
            return Err(match (title, status) {
                (true, Some(s)) => Error::Problem(u16::try_from(s).unwrap_or(0)),
                _ => Error::Missing,
            });
        };
        let mut it = Elems::new(list);
        for _ in it.by_ref() {}
        if it.failed {
            return Err(Error::NotJson);
        }
        *self = Self::new();
        for v in Elems::new(list) {
            if let Val::Obj(o) = v {
                if let Some(a) = parse_alert(o) {
                    self.insert(a);
                }
            }
        }
        Ok(())
    }

    /// How many are in force at `now`.
    pub fn active_count(&self, now: u32) -> usize {
        self.as_slice().iter().filter(|a| a.active(now)).count()
    }

    /// The `i`th alert in force at `now`, most important first.
    pub fn active(&self, now: u32, i: usize) -> Option<&Alert> {
        self.as_slice().iter().filter(|a| a.active(now)).nth(i)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn al(sev: Severity, urg: u8, onset: u32, name: &[u8]) -> Alert {
        Alert {
            severity: sev,
            urgency: urg,
            certainty: 1,
            onset,
            event: Text::from_plain(name),
            ..Alert::default()
        }
    }

    #[test]
    fn insert_keeps_order_and_drops_the_least() {
        let mut a: Alerts<3> = Alerts::new();
        a.insert(al(Severity::Minor, 1, 10, b"m"));
        a.insert(al(Severity::Extreme, 1, 10, b"x"));
        a.insert(al(Severity::Moderate, 1, 10, b"o"));
        a.insert(al(Severity::Severe, 1, 10, b"s"));
        let names: Vec<_> = a
            .as_slice()
            .iter()
            .map(|x| x.event.as_bytes().to_vec())
            .collect();
        assert_eq!(names, [b"x".to_vec(), b"s".to_vec(), b"o".to_vec()]);
        assert_eq!(a.dropped, 1);
        a.insert(al(Severity::Unknown, 4, 0, b"u"));
        assert_eq!(a.dropped, 2);
        assert_eq!(a.n, 3);
        // Same severity: more urgent first, then earlier onset.
        let mut b: Alerts<4> = Alerts::new();
        b.insert(al(Severity::Severe, 2, 5, b"later"));
        b.insert(al(Severity::Severe, 0, 50, b"now"));
        b.insert(al(Severity::Severe, 2, 1, b"early"));
        let names: Vec<_> = b
            .as_slice()
            .iter()
            .map(|x| x.event.as_bytes().to_vec())
            .collect();
        assert_eq!(
            names,
            [b"now".to_vec(), b"early".to_vec(), b"later".to_vec()]
        );
    }

    #[test]
    fn red_is_moderate_and_up() {
        assert!(
            Severity::Extreme.is_red() && Severity::Severe.is_red() && Severity::Moderate.is_red()
        );
        assert!(!Severity::Minor.is_red() && !Severity::Unknown.is_red());
        for c in 0..6 {
            assert_eq!(Severity::from_code(c) as u8, c.min(4));
        }
    }

    #[test]
    fn active_by_end_time() {
        let a = Alert {
            ends: 100,
            expires: 50,
            ..Alert::default()
        };
        assert!(a.active(99) && !a.active(100));
        let b = Alert {
            expires: 50,
            ..Alert::default()
        };
        assert!(b.active(49) && !b.active(50));
        assert!(Alert::default().active(u32::MAX));
    }
}
