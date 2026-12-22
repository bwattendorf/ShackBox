//! When nets start: next start, on now, the next N nets, and the events
//! (reminder, start) of the nets the operator follows.
//!
//! Times are seconds since 1970-01-01 UTC (`i64`). A net's days are counted
//! in its own time zone: "Monday 20:00 America/New_York" is Monday evening
//! in New York (Tuesday 00:00 or 01:00 UTC, by the season). `radio` is the
//! radio's own zone, used by nets whose time is [`TzSel::Radio`].

use crate::{zones, Book, Net, Repeat, TzSel, Zone, LAST_WEEK};
use tz::rules::{civil_from_days, days_from_civil, weekday};

const DAY: i64 = 86_400;
/// Search this many days ahead for a start (the rarest rule, the fifth
/// weekday of a month, can be three months apart).
const HORIZON_DAYS: i64 = 400;
/// No zone is further than this from UTC.
const MAX_OFF: i64 = 15 * 3600;

fn days_in_month(y: i32, m: u32) -> i64 {
    let next = if m == 12 {
        days_from_civil(y + 1, 1, 1)
    } else {
        days_from_civil(y, m + 1, 1)
    };
    next - days_from_civil(y, m, 1)
}

/// True if the net meets on local day `d` (days since 1970 in its zone).
pub fn meets_on(r: Repeat, d: i64) -> bool {
    let wd = weekday(d);
    match r {
        Repeat::Daily => true,
        Repeat::Weekly(mask) => mask & crate::day_bit(wd) != 0,
        Repeat::Monthly { weeks, weekday: w } => {
            if wd != u32::from(w) {
                return false;
            }
            let (y, m, dd) = civil_from_days(d);
            let nth = (dd - 1) / 7; // 0-based week of the month
            let last = i64::from(dd) + 7 > days_in_month(y, m);
            weeks & (1 << nth) != 0 || (last && weeks & LAST_WEEK != 0)
        }
    }
}

/// UTC start of the net on its local day `d`.
pub fn start_on(n: &Net, d: i64, radio: Zone) -> i64 {
    let local = d * DAY + i64::from(n.start_min) * 60;
    match n.tz {
        TzSel::Utc => local,
        TzSel::Fixed(m) => local - i64::from(m) * 60,
        TzSel::Named(id) => match zones::zone(id) {
            Some(z) => zones::local_to_utc(z, local),
            None => local,
        },
        TzSel::Radio => zones::local_to_utc(radio, local),
    }
}

/// The first start of `n` at or after `after`; None if it never meets
/// within the search horizon (not for a valid net).
pub fn next_start(n: &Net, after: i64, radio: Zone) -> Option<i64> {
    let first = (after - MAX_OFF).div_euclid(DAY);
    (first..first + HORIZON_DAYS)
        .filter(|&d| meets_on(n.repeat, d))
        .map(|d| start_on(n, d, radio))
        .find(|&s| s >= after)
}

/// The start of the meeting of `n` that is on at `now`, if one is.
pub fn on_at(n: &Net, now: i64, radio: Zone) -> Option<i64> {
    let dur = i64::from(n.dur_min.max(1)) * 60;
    next_start(n, now - dur + 1, radio).filter(|&s| s <= now)
}

/// One meeting of a net.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Meeting {
    /// The net's index in the book.
    pub net: usize,
    /// UTC start.
    pub start: i64,
}

/// What happened to a followed net.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    /// The reminder: the net starts in `remind_min` minutes.
    Remind,
    /// The net starts now ("join?").
    Start,
}

/// An event of a followed net.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Event {
    pub net: usize,
    pub kind: Kind,
    /// When the event is due (UTC).
    pub at: i64,
    /// The meeting's start (UTC).
    pub start: i64,
}

impl<const N: usize> Book<N> {
    /// Nets on at `now`, in book order, into `out`; how many were found
    /// (may be more than `out` holds; only `out.len()` are written).
    pub fn on_now(&self, now: i64, radio: Zone, out: &mut [Meeting]) -> usize {
        let mut k = 0;
        for (i, n) in self.nets().iter().enumerate() {
            if let Some(start) = on_at(n, now, radio) {
                if let Some(o) = out.get_mut(k) {
                    *o = Meeting { net: i, start };
                }
                k += 1;
            }
        }
        k
    }

    /// The next `out.len()` meetings starting at or after `from`, earliest
    /// first (a daily net can appear more than once); ties in book order.
    /// With `followed_only`, only the nets the operator follows. How many
    /// were written.
    pub fn upcoming(
        &self,
        from: i64,
        radio: Zone,
        followed_only: bool,
        out: &mut [Meeting],
    ) -> usize {
        let mut next = [None::<i64>; N];
        for (slot, n) in next.iter_mut().zip(self.nets()) {
            if !followed_only || n.follow {
                *slot = next_start(n, from, radio);
            }
        }
        let mut k = 0;
        while k < out.len() {
            let best = next
                .iter()
                .enumerate()
                .filter_map(|(i, s)| s.map(|s| (s, i)))
                .min();
            let Some((start, i)) = best else { break };
            if let Some(o) = out.get_mut(k) {
                *o = Meeting { net: i, start };
            }
            k += 1;
            let after = self
                .nets()
                .get(i)
                .and_then(|n| next_start(n, start + 1, radio));
            if let Some(s) = next.get_mut(i) {
                *s = after;
            }
        }
        k
    }

    /// Events of followed nets due after `prev` and up to `now` (the time of
    /// the last call and this one): at most one reminder and one start per
    /// net per call, so call it every few seconds or minutes. Start with
    /// `prev` = the time at power-up, or old events are reported. How many
    /// were found (only `out.len()` are written), in book order.
    pub fn events(&self, prev: i64, now: i64, radio: Zone, out: &mut [Event]) -> usize {
        let mut k = 0;
        let mut push = |e: Event| {
            if let Some(o) = out.get_mut(k) {
                *o = e;
            }
            k += 1;
        };
        if now <= prev {
            return 0;
        }
        for (i, n) in self.nets().iter().enumerate() {
            if !n.follow {
                continue;
            }
            let r = i64::from(n.remind_min) * 60;
            if r > 0 {
                if let Some(s) = next_start(n, prev + 1 + r, radio) {
                    if s - r <= now {
                        push(Event {
                            net: i,
                            kind: Kind::Remind,
                            at: s - r,
                            start: s,
                        });
                    }
                }
            }
            if let Some(s) = next_start(n, prev + 1, radio) {
                if s <= now {
                    push(Event {
                        net: i,
                        kind: Kind::Start,
                        at: s,
                        start: s,
                    });
                }
            }
        }
        k
    }

    /// When the next event of a followed net is due, strictly after
    /// `after` (the firmware can sleep until then).
    pub fn next_event_at(&self, after: i64, radio: Zone) -> Option<i64> {
        let mut best: Option<i64> = None;
        for n in self.nets().iter().filter(|n| n.follow) {
            let r = i64::from(n.remind_min) * 60;
            let s = next_start(n, after + 1, radio);
            let rem = if r > 0 {
                next_start(n, after + 1 + r, radio).map(|s| s - r)
            } else {
                None
            };
            for t in [s, rem].into_iter().flatten() {
                best = Some(best.map_or(t, |b| b.min(t)));
            }
        }
        best
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{day_bit, Mode, Text};
    use tz::Rule;

    const UTC: Zone = Zone {
        std_min: 0,
        rule: Rule::None,
    };

    fn t(y: i32, m: u32, d: u32, h: i64, min: i64) -> i64 {
        days_from_civil(y, m, d) * DAY + h * 3600 + min * 60
    }

    fn net(repeat: Repeat, start_min: u16, tz: TzSel) -> Net {
        Net {
            name: Text::new(b"Made-up Net"),
            freq_hz: 146_520_000,
            mode: Mode::Fm,
            repeat,
            start_min,
            tz,
            ..Net::EMPTY
        }
    }

    const MON: u8 = day_bit(1);
    const SUN: u8 = day_bit(0);

    #[test]
    fn weekly_utc_and_midnight_wrap() {
        // 2026-12-21 is a Monday.
        assert_eq!(weekday(days_from_civil(2026, 12, 21)), 1);
        let n = net(Repeat::Weekly(MON), 23 * 60 + 30, TzSel::Utc);
        let after = t(2026, 12, 21, 0, 0);
        assert_eq!(next_start(&n, after, UTC), Some(t(2026, 12, 21, 23, 30)));
        // A 90 minute net that starts 23:30 Monday is on at 00:30 Tuesday.
        let n = Net { dur_min: 90, ..n };
        assert_eq!(
            on_at(&n, t(2026, 12, 22, 0, 30), UTC),
            Some(t(2026, 12, 21, 23, 30))
        );
        assert_eq!(on_at(&n, t(2026, 12, 22, 1, 0), UTC), None);
        assert_eq!(
            on_at(&n, t(2026, 12, 22, 0, 59), UTC),
            Some(t(2026, 12, 21, 23, 30))
        );
        assert_eq!(on_at(&n, t(2026, 12, 21, 23, 29), UTC), None);
        // Exactly at the start counts as the next start and as on.
        assert_eq!(
            next_start(&n, t(2026, 12, 21, 23, 30), UTC),
            Some(t(2026, 12, 21, 23, 30))
        );
        assert_eq!(
            next_start(&n, t(2026, 12, 21, 23, 31), UTC),
            Some(t(2026, 12, 28, 23, 30))
        );
    }

    #[test]
    fn local_evening_net_is_next_day_in_utc() {
        // Monday 20:00 New York, winter: Tuesday 01:00 UTC.
        let ny = zones::find(b"ET").unwrap();
        let n = net(Repeat::Weekly(MON), 20 * 60, TzSel::Named(ny));
        assert_eq!(
            next_start(&n, t(2026, 12, 21, 0, 0), UTC),
            Some(t(2026, 12, 22, 1, 0))
        );
        // Looking from Tuesday 00:30 UTC (still Monday evening there), the
        // same meeting is next.
        assert_eq!(
            next_start(&n, t(2026, 12, 22, 0, 30), UTC),
            Some(t(2026, 12, 22, 1, 0))
        );
        // In July: Tuesday 00:00 UTC.
        assert_eq!(
            next_start(&n, t(2026, 7, 1, 0, 0), UTC),
            Some(t(2026, 7, 7, 0, 0))
        );
    }

    #[test]
    fn dst_changeover_weeks_us() {
        let ny = zones::find(b"America/New_York").unwrap();
        // Daily 21:00 New York, around 2027-03-14 (US DST starts).
        let n = net(Repeat::Daily, 21 * 60, TzSel::Named(ny));
        let mut out = [Meeting { net: 0, start: 0 }; 4];
        let mut b: Book<4> = Book::new();
        b.add(n).unwrap();
        assert_eq!(b.upcoming(t(2027, 3, 12, 12, 0), UTC, false, &mut out), 4);
        let starts: Vec<i64> = out.iter().map(|m| m.start).collect();
        assert_eq!(
            starts,
            [
                t(2027, 3, 13, 2, 0),
                t(2027, 3, 14, 2, 0),
                t(2027, 3, 15, 1, 0),
                t(2027, 3, 16, 1, 0)
            ]
        );
        // Around 2027-11-07 (DST ends).
        assert_eq!(b.upcoming(t(2027, 11, 5, 12, 0), UTC, false, &mut out), 4);
        let starts: Vec<i64> = out.iter().map(|m| m.start).collect();
        assert_eq!(
            starts,
            [
                t(2027, 11, 6, 1, 0),
                t(2027, 11, 7, 1, 0),
                t(2027, 11, 8, 2, 0),
                t(2027, 11, 9, 2, 0)
            ]
        );
    }

    #[test]
    fn net_inside_the_changeover_hours() {
        let ny = zones::find(b"ET").unwrap();
        // Sunday 01:30 New York on 2026-11-01 happens twice: the first
        // (EDT, 05:30 UTC) is the start.
        let n = net(Repeat::Weekly(SUN), 90, TzSel::Named(ny));
        assert_eq!(
            next_start(&n, t(2026, 10, 31, 12, 0), UTC),
            Some(t(2026, 11, 1, 5, 30))
        );
        // Sunday 02:30 New York on 2027-03-14 does not exist: 07:30 UTC.
        let n = net(Repeat::Weekly(SUN), 150, TzSel::Named(ny));
        assert_eq!(
            next_start(&n, t(2027, 3, 13, 12, 0), UTC),
            Some(t(2027, 3, 14, 7, 30))
        );
        // and the week after, 06:30 UTC (02:30 EDT).
        assert_eq!(
            next_start(&n, t(2027, 3, 15, 0, 0), UTC),
            Some(t(2027, 3, 21, 6, 30))
        );
    }

    #[test]
    fn dst_changeover_eu_and_southern() {
        let ldn = zones::find(b"Europe/London").unwrap();
        // Daily 19:00 London across 2027-03-28 (EU summer time).
        let n = net(Repeat::Daily, 19 * 60, TzSel::Named(ldn));
        assert_eq!(
            next_start(&n, t(2027, 3, 27, 20, 0), UTC),
            Some(t(2027, 3, 28, 18, 0))
        );
        assert_eq!(
            next_start(&n, t(2027, 3, 27, 0, 0), UTC),
            Some(t(2027, 3, 27, 19, 0))
        );
        let syd = zones::find(b"Australia/Sydney").unwrap();
        // Daily 19:00 Sydney across 2027-04-04 (summer time ends).
        let n = net(Repeat::Daily, 19 * 60, TzSel::Named(syd));
        assert_eq!(
            next_start(&n, t(2027, 4, 3, 0, 0), UTC),
            Some(t(2027, 4, 3, 8, 0))
        );
        assert_eq!(
            next_start(&n, t(2027, 4, 3, 9, 0), UTC),
            Some(t(2027, 4, 4, 9, 0))
        );
    }

    #[test]
    fn radio_local_follows_the_radio() {
        let n = net(Repeat::Daily, 20 * 60, TzSel::Radio);
        let east = Zone {
            std_min: -300,
            rule: Rule::Us,
        };
        let west = Zone {
            std_min: -480,
            rule: Rule::Us,
        };
        assert_eq!(
            next_start(&n, t(2026, 12, 21, 12, 0), east),
            Some(t(2026, 12, 22, 1, 0))
        );
        assert_eq!(
            next_start(&n, t(2026, 12, 21, 12, 0), west),
            Some(t(2026, 12, 22, 4, 0))
        );
        let n = net(Repeat::Daily, 20 * 60, TzSel::Fixed(-180));
        assert_eq!(
            next_start(&n, t(2026, 12, 21, 12, 0), west),
            Some(t(2026, 12, 21, 23, 0))
        );
    }

    #[test]
    fn monthly_nth_and_last() {
        // 2nd and 4th Tuesday, 19:30 UTC. December 2026: Tuesdays 1, 8, 15,
        // 22, 29.
        let n = net(
            Repeat::Monthly {
                weeks: 0b1010,
                weekday: 2,
            },
            19 * 60 + 30,
            TzSel::Utc,
        );
        assert_eq!(
            next_start(&n, t(2026, 12, 1, 0, 0), UTC),
            Some(t(2026, 12, 8, 19, 30))
        );
        assert_eq!(
            next_start(&n, t(2026, 12, 9, 0, 0), UTC),
            Some(t(2026, 12, 22, 19, 30))
        );
        assert_eq!(
            next_start(&n, t(2026, 12, 23, 0, 0), UTC),
            Some(t(2027, 1, 12, 19, 30))
        );
        // Last Tuesday: 29 December.
        let n = net(
            Repeat::Monthly {
                weeks: LAST_WEEK,
                weekday: 2,
            },
            0,
            TzSel::Utc,
        );
        assert_eq!(
            next_start(&n, t(2026, 12, 1, 0, 0), UTC),
            Some(t(2026, 12, 29, 0, 0))
        );
        // Fifth Monday: none in January 2027 (4 Mondays), March 2027 has
        // 1, 8, 15, 22, 29.
        let n = net(
            Repeat::Monthly {
                weeks: 1 << 4,
                weekday: 1,
            },
            0,
            TzSel::Utc,
        );
        assert_eq!(
            next_start(&n, t(2027, 1, 1, 0, 0), UTC),
            Some(t(2027, 3, 29, 0, 0))
        );
        // Leap February: 2028-02-29 is a Tuesday, the 5th and last.
        let n = net(
            Repeat::Monthly {
                weeks: LAST_WEEK,
                weekday: 2,
            },
            0,
            TzSel::Utc,
        );
        assert_eq!(
            next_start(&n, t(2028, 2, 1, 0, 0), UTC),
            Some(t(2028, 2, 29, 0, 0))
        );
    }

    #[test]
    fn upcoming_merges_and_filters() {
        let mut b: Book<4> = Book::new();
        b.add(net(Repeat::Daily, 12 * 60, TzSel::Utc)).unwrap();
        let mut w = net(Repeat::Weekly(MON), 13 * 60, TzSel::Utc);
        w.name = Text::new(b"Weekly");
        w.follow = true;
        b.add(w).unwrap();
        let mut out = [Meeting { net: 9, start: 0 }; 5];
        assert_eq!(b.upcoming(t(2026, 12, 21, 0, 0), UTC, false, &mut out), 5);
        let got: Vec<(usize, i64)> = out.iter().map(|m| (m.net, m.start)).collect();
        assert_eq!(
            got,
            [
                (0, t(2026, 12, 21, 12, 0)),
                (1, t(2026, 12, 21, 13, 0)),
                (0, t(2026, 12, 22, 12, 0)),
                (0, t(2026, 12, 23, 12, 0)),
                (0, t(2026, 12, 24, 12, 0)),
            ]
        );
        assert_eq!(
            b.upcoming(t(2026, 12, 21, 0, 0), UTC, true, &mut out[..2]),
            2
        );
        assert_eq!((out[0].net, out[1].start), (1, t(2026, 12, 28, 13, 0)));
        let empty: Book<1> = Book::new();
        assert_eq!(empty.upcoming(0, UTC, false, &mut out), 0);
    }

    #[test]
    fn on_now_lists_running_nets() {
        let mut b: Book<4> = Book::new();
        b.add(net(Repeat::Daily, 12 * 60, TzSel::Utc)).unwrap();
        let mut o = net(Repeat::Daily, 12 * 60 + 30, TzSel::Utc);
        o.name = Text::new(b"Other");
        b.add(o).unwrap();
        let mut out = [Meeting { net: 0, start: 0 }; 1];
        assert_eq!(b.on_now(t(2026, 12, 21, 12, 45), UTC, &mut out), 2);
        assert_eq!(
            out[0],
            Meeting {
                net: 0,
                start: t(2026, 12, 21, 12, 0)
            }
        );
        assert_eq!(b.on_now(t(2026, 12, 21, 11, 59), UTC, &mut out), 0);
    }

    #[test]
    fn reminder_and_start_events() {
        let mut b: Book<4> = Book::new();
        let mut n = net(Repeat::Daily, 20 * 60, TzSel::Utc);
        n.follow = true;
        n.remind_min = 15;
        b.add(n).unwrap();
        let mut not = net(Repeat::Daily, 20 * 60, TzSel::Utc);
        not.name = Text::new(b"Not followed");
        b.add(not).unwrap();
        let mut out = [Event {
            net: 9,
            kind: Kind::Start,
            at: 0,
            start: 0,
        }; 4];
        // Polling every minute from 19:40 to 20:05 gives the reminder once
        // at 19:45 and the start once at 20:00.
        let mut seen = Vec::new();
        let mut prev = t(2026, 12, 21, 19, 40);
        for m in 41..=65 {
            let now = t(2026, 12, 21, 19, m);
            let k = b.events(prev, now, UTC, &mut out);
            seen.extend(out[..k].iter().map(|e| (e.kind, e.at, now)));
            prev = now;
        }
        assert_eq!(
            seen,
            [
                (
                    Kind::Remind,
                    t(2026, 12, 21, 19, 45),
                    t(2026, 12, 21, 19, 45)
                ),
                (Kind::Start, t(2026, 12, 21, 20, 0), t(2026, 12, 21, 20, 0)),
            ]
        );
        assert_eq!(
            b.next_event_at(t(2026, 12, 21, 19, 40), UTC),
            Some(t(2026, 12, 21, 19, 45))
        );
        assert_eq!(
            b.next_event_at(t(2026, 12, 21, 19, 45), UTC),
            Some(t(2026, 12, 21, 20, 0))
        );
        assert_eq!(
            b.next_event_at(t(2026, 12, 21, 20, 0), UTC),
            Some(t(2026, 12, 22, 19, 45))
        );
        assert_eq!(b.events(10, 10, UTC, &mut out), 0);
    }

    #[test]
    fn every_valid_rule_meets_within_the_horizon() {
        for wd in 0..7u8 {
            for weeks in 1..0x40u8 {
                let n = net(Repeat::Monthly { weeks, weekday: wd }, 0, TzSel::Utc);
                for y in [2026, 2027, 2028] {
                    assert!(next_start(&n, t(y, 1, 1, 0, 0), UTC).is_some());
                }
            }
        }
        for mask in 1..0x80u8 {
            let n = net(Repeat::Weekly(mask), 0, TzSel::Utc);
            let s = next_start(&n, 0, UTC).unwrap();
            assert!(s < 7 * DAY);
        }
    }
}
