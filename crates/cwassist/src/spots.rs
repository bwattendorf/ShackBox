//! The stations heard, ranked, with a "next" key.
//!
//! Every call the skimmer spots (or the decoder confirms) goes in with
//! [`SpotList::heard`]; the same call heard again updates its entry
//! (frequency, strength, speed, time) rather than adding a second one.
//! Entries not heard for [`SpotList::max_age_ms`] drop out.
//!
//! [`SpotList::next`] is the "next station" key: it ranks what is left by
//! the chosen [`Order`] and gives the best-ranked station not yet given
//! since the walk began; when every station has been given once, the walk
//! starts again from the top. A station that appears in the middle of a
//! walk is ungiven, so it comes up in its place. The key only says where
//! to tune; the page does the tuning (receive only).

use crate::{Call, Tuning};

/// The ranking.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Order {
    /// Highest signal-to-noise first.
    Strongest,
    /// The station first heard most recently first.
    Newest,
    /// Wanted calls first, then new ones for the awards, then stations
    /// not yet in the log on this band, then the rest; strongest first
    /// within each.
    Unworked,
}

impl Order {
    pub fn from_u8(n: u8) -> Option<Order> {
        match n {
            0 => Some(Order::Strongest),
            1 => Some(Order::Newest),
            2 => Some(Order::Unworked),
            _ => None,
        }
    }
}

/// One station.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Entry {
    pub call: Call,
    /// Radio frequency, Hz.
    pub freq_hz: u32,
    /// Signal to noise, dB (whole dB).
    pub snr_db: i16,
    /// Speed, WPM.
    pub wpm: u8,
    /// First and last heard, ms (the caller's clock, increasing).
    pub first_ms: u32,
    pub last_ms: u32,
    /// The award `NEW_*` bits for this call (0 = nothing new).
    pub new_bits: u32,
    /// On the wanted list.
    pub wanted: bool,
    /// Already in the log on this band (a dupe).
    pub worked: bool,
    given: bool,
}

/// What is known about a station when it is heard.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Heard {
    pub freq_hz: u32,
    pub snr_db: i16,
    pub wpm: u8,
    pub new_bits: u32,
    pub wanted: bool,
    pub worked: bool,
}

impl Heard {
    /// From a skimmer spot and how the radio is tuned. The SNR and speed
    /// are rounded and kept in range.
    pub fn from_spot(s: &skimmer::Spot, t: &Tuning) -> Heard {
        Heard::from_parts(s.offset_hz, s.snr_db, s.wpm, t)
    }

    /// The same from the spot's numbers: audio offset (Hz), SNR (dB) and
    /// speed (WPM).
    pub fn from_parts(offset_hz: f32, snr_db: f32, wpm: f32, t: &Tuning) -> Heard {
        // Add or take a half, then `as` cuts towards zero: rounding.
        let half = |x: f32| {
            if !x.is_finite() {
                0.0
            } else if x >= 0.0 {
                x + 0.5
            } else {
                x - 0.5
            }
        };
        let snr = half(snr_db);
        let wpm = half(wpm);
        Heard {
            freq_hz: t.rf_hz(offset_hz),
            // `as` saturates: out-of-range values clamp, never panic.
            snr_db: (snr.clamp(-99.0, 99.0)) as i16,
            wpm: (wpm.clamp(0.0, 99.0)) as u8,
            ..Heard::default()
        }
    }
}

/// Default time a station stays without being heard, ms (ten minutes).
pub const MAX_AGE_MS: u32 = 600_000;

/// Up to `N` stations.
pub struct SpotList<const N: usize> {
    e: [Entry; N],
    n: usize,
    /// Entries not heard for this long drop out, ms.
    pub max_age_ms: u32,
}

impl<const N: usize> Default for SpotList<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> SpotList<N> {
    pub const fn new() -> Self {
        const E: Entry = Entry {
            call: Call {
                b: [0; crate::CALL_MAX],
                n: 0,
            },
            freq_hz: 0,
            snr_db: 0,
            wpm: 0,
            first_ms: 0,
            last_ms: 0,
            new_bits: 0,
            wanted: false,
            worked: false,
            given: false,
        };
        SpotList {
            e: [E; N],
            n: 0,
            max_age_ms: MAX_AGE_MS,
        }
    }

    pub fn len(&self) -> usize {
        self.n
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }

    pub fn clear(&mut self) {
        self.n = 0;
    }

    /// The entries, in no particular order.
    pub fn entries(&self) -> &[Entry] {
        self.e.get(..self.n).unwrap_or(&[])
    }

    /// A station was heard at `t_ms`. A word that is not a call is
    /// ignored (false). When the list is full, the station heard longest
    /// ago makes room.
    pub fn heard(&mut self, word: &[u8], h: &Heard, t_ms: u32) -> bool {
        let Some(call) = Call::new(word) else {
            return false;
        };
        let i = match self.entries().iter().position(|e| e.call == call) {
            Some(i) => i,
            None => {
                let i = if self.n < N {
                    self.n += 1;
                    self.n - 1
                } else {
                    match self.oldest(t_ms) {
                        Some(i) => i,
                        None => return false,
                    }
                };
                if let Some(e) = self.e.get_mut(i) {
                    *e = Entry {
                        call,
                        first_ms: t_ms,
                        ..Entry::default()
                    };
                }
                i
            }
        };
        let Some(e) = self.e.get_mut(i) else {
            return false;
        };
        e.freq_hz = h.freq_hz;
        e.snr_db = h.snr_db;
        e.wpm = h.wpm;
        e.new_bits = h.new_bits;
        e.wanted = h.wanted;
        e.worked = h.worked;
        e.last_ms = t_ms;
        true
    }

    fn oldest(&self, now: u32) -> Option<usize> {
        self.entries()
            .iter()
            .enumerate()
            .max_by_key(|(_, e)| now.wrapping_sub(e.last_ms))
            .map(|(i, _)| i)
    }

    /// Mark a call worked (logged) or not: it moves down the
    /// [`Order::Unworked`] ranking.
    pub fn set_worked(&mut self, word: &[u8], worked: bool) {
        let Some(call) = Call::new(word) else { return };
        let n = self.n;
        if let Some(e) = self.e.iter_mut().take(n).find(|e| e.call == call) {
            e.worked = worked;
        }
    }

    /// Drop the stations not heard within `max_age_ms` of `now_ms`.
    pub fn age(&mut self, now_ms: u32) {
        let max = self.max_age_ms;
        let mut w = 0;
        for r in 0..self.n {
            let Some(&e) = self.e.get(r) else { break };
            if now_ms.wrapping_sub(e.last_ms) < max {
                if let Some(d) = self.e.get_mut(w) {
                    *d = e;
                }
                w += 1;
            }
        }
        self.n = w;
    }

    /// Is entry `a` ranked ahead of entry `b`?
    fn ahead(order: Order, a: &Entry, b: &Entry) -> bool {
        // Ties: stronger, then newer, then the lower frequency, so the
        // ranking never depends on the list's order.
        let tie = (a.snr_db, a.first_ms, u32::MAX - a.freq_hz)
            > (b.snr_db, b.first_ms, u32::MAX - b.freq_hz);
        let key = |e: &Entry| -> u8 {
            if e.wanted {
                3
            } else if e.new_bits != 0 {
                2
            } else if !e.worked {
                1
            } else {
                0
            }
        };
        match order {
            Order::Strongest => tie,
            Order::Newest => {
                (a.first_ms, a.snr_db, u32::MAX - a.freq_hz)
                    > (b.first_ms, b.snr_db, u32::MAX - b.freq_hz)
            }
            Order::Unworked => match key(a).cmp(&key(b)) {
                core::cmp::Ordering::Equal => tie,
                o => o == core::cmp::Ordering::Greater,
            },
        }
    }

    /// The entries' indices in ranked order into `out`; how many.
    pub fn ranked(&self, order: Order, out: &mut [usize]) -> usize {
        let mut k = 0;
        for i in 0..self.n {
            let Some(e) = self.e.get(i) else { break };
            // Insertion sort: the list is small.
            let mut j = k.min(out.len());
            while j > 0 {
                let ahead = out
                    .get(j - 1)
                    .and_then(|&p| self.e.get(p))
                    .is_some_and(|p| Self::ahead(order, e, p));
                if !ahead {
                    break;
                }
                j -= 1;
            }
            if j >= out.len() {
                continue;
            }
            let end = k.min(out.len() - 1);
            out.copy_within(j..end, j + 1);
            if let Some(o) = out.get_mut(j) {
                *o = i;
            }
            k = (k + 1).min(out.len());
        }
        k
    }

    /// The "next station" key: ages the list out at `now_ms`, then gives
    /// the best-ranked station not given since the walk began (starting a
    /// new walk when all have been given). `None` when the list is empty.
    pub fn next(&mut self, order: Order, now_ms: u32) -> Option<Entry> {
        self.age(now_ms);
        if self.n == 0 {
            return None;
        }
        if self.entries().iter().all(|e| e.given) {
            let n = self.n;
            for e in self.e.iter_mut().take(n) {
                e.given = false;
            }
        }
        let mut best: Option<usize> = None;
        for i in 0..self.n {
            let Some(e) = self.e.get(i) else { break };
            if e.given {
                continue;
            }
            let better = best
                .and_then(|b| self.e.get(b))
                .is_none_or(|b| Self::ahead(order, e, b));
            if better {
                best = Some(i);
            }
        }
        let e = self.e.get_mut(best?)?;
        e.given = true;
        Some(*e)
    }

    /// Start the walk again from the top (after a band change, say).
    pub fn restart(&mut self) {
        let n = self.n;
        for e in self.e.iter_mut().take(n) {
            e.given = false;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn h(freq: u32, snr: i16) -> Heard {
        Heard {
            freq_hz: freq,
            snr_db: snr,
            wpm: 22,
            ..Heard::default()
        }
    }

    fn calls(l: &mut SpotList<8>, order: Order, now: u32, n: usize) -> Vec<String> {
        (0..n)
            .filter_map(|_| l.next(order, now))
            .map(|e| e.call.as_str().to_string())
            .collect()
    }

    #[test]
    fn next_walks_strongest_first_without_repeating_then_starts_over() {
        let mut l = SpotList::<8>::new();
        assert!(l.heard(b"K1ABC", &h(7_025_000, 10), 0));
        assert!(l.heard(b"N0CALL", &h(7_026_000, 25), 10));
        assert!(l.heard(b"W1BAW", &h(7_027_000, 3), 20));
        assert!(!l.heard(b"5NN", &h(7_028_000, 30), 30), "not a call");
        assert_eq!(
            calls(&mut l, Order::Strongest, 100, 4),
            ["N0CALL", "K1ABC", "W1BAW", "N0CALL"]
        );
    }

    #[test]
    fn newest_order_and_a_station_arriving_mid_walk() {
        let mut l = SpotList::<8>::new();
        l.heard(b"K1ABC", &h(7_025_000, 10), 0);
        l.heard(b"N0CALL", &h(7_026_000, 25), 10);
        assert_eq!(
            l.next(Order::Newest, 20).map(|e| e.call),
            Call::new(b"N0CALL")
        );
        // A newer station appears: it is next, before the walk's rest.
        l.heard(b"W1BAW", &h(7_027_000, 3), 30);
        assert_eq!(calls(&mut l, Order::Newest, 40, 2), ["W1BAW", "K1ABC"]);
        // Hearing a station again does not make it "new" again.
        l.heard(b"K1ABC", &h(7_025_100, 40), 50);
        assert_eq!(
            calls(&mut l, Order::Newest, 60, 3),
            ["W1BAW", "N0CALL", "K1ABC"]
        );
    }

    #[test]
    fn unworked_order_puts_wanted_then_new_then_unworked_first() {
        let mut l = SpotList::<8>::new();
        l.heard(
            b"K1ABC",
            &Heard {
                worked: true,
                ..h(1, 30)
            },
            0,
        );
        l.heard(b"K2ABC", &h(2, 5), 0);
        l.heard(
            b"K3ABC",
            &Heard {
                new_bits: 1,
                ..h(3, 1)
            },
            0,
        );
        l.heard(
            b"K4ABC",
            &Heard {
                wanted: true,
                worked: true,
                ..h(4, -5)
            },
            0,
        );
        l.heard(b"K5ABC", &h(5, 9), 0);
        assert_eq!(
            calls(&mut l, Order::Unworked, 1, 5),
            ["K4ABC", "K3ABC", "K5ABC", "K2ABC", "K1ABC"]
        );
        let mut idx = [0usize; 8];
        let n = l.ranked(Order::Strongest, &mut idx);
        let r: Vec<&str> = idx[..n]
            .iter()
            .map(|&i| l.entries()[i].call.as_str())
            .collect();
        assert_eq!(r, ["K1ABC", "K5ABC", "K2ABC", "K3ABC", "K4ABC"]);
        // Logging one moves it down.
        l.set_worked(b"K5ABC", true);
        l.restart();
        assert_eq!(
            calls(&mut l, Order::Unworked, 2, 3),
            ["K4ABC", "K3ABC", "K2ABC"]
        );
    }

    #[test]
    fn ranking_into_a_short_buffer_keeps_the_best() {
        let mut l = SpotList::<8>::new();
        for (i, snr) in [3, 20, 7, 15, 1].iter().enumerate() {
            l.heard(format!("K{}ABC", i).as_bytes(), &h(i as u32, *snr), 0);
        }
        let mut idx = [0usize; 2];
        assert_eq!(l.ranked(Order::Strongest, &mut idx), 2);
        let r: Vec<i16> = idx.iter().map(|&i| l.entries()[i].snr_db).collect();
        assert_eq!(r, [20, 15]);
        assert_eq!(l.ranked(Order::Strongest, &mut []), 0);
    }

    #[test]
    fn stations_age_out_and_a_full_list_drops_the_stalest() {
        let mut l = SpotList::<3>::new();
        l.max_age_ms = 1_000;
        l.heard(b"K1ABC", &h(1, 1), 0);
        l.heard(b"K2ABC", &h(2, 2), 100);
        l.heard(b"K3ABC", &h(3, 3), 200);
        l.heard(b"K1ABC", &h(1, 1), 300);
        // Full: K2ABC (heard longest ago) makes room.
        l.heard(b"K4ABC", &h(4, 4), 400);
        let mut v: Vec<&str> = l.entries().iter().map(|e| e.call.as_str()).collect();
        v.sort();
        assert_eq!(v, ["K1ABC", "K3ABC", "K4ABC"]);
        // At 1250 K3ABC (200) is over a second old; K1ABC (300) is not.
        let got: Vec<String> = (0..3)
            .filter_map(|_| l.next(Order::Strongest, 1_250))
            .map(|e| e.call.as_str().to_string())
            .collect();
        assert_eq!(got, ["K4ABC", "K1ABC", "K4ABC"]);
        assert_eq!(l.next(Order::Strongest, 10_000), None);
        assert!(l.is_empty());
    }

    #[test]
    fn an_update_keeps_one_entry_and_takes_the_new_frequency() {
        let mut l = SpotList::<8>::new();
        l.heard(b"K1ABC", &h(7_025_000, 10), 0);
        l.heard(b"k1abc/p", &h(7_025_300, 12), 50);
        assert_eq!(l.len(), 1);
        let e = l.entries()[0];
        assert_eq!(
            (e.freq_hz, e.snr_db, e.first_ms, e.last_ms),
            (7_025_300, 12, 0, 50)
        );
    }

    #[test]
    fn from_a_skimmer_spots_numbers() {
        let t = Tuning {
            dial_hz: 14_025_000,
            pitch_hz: 600,
            reverse: false,
        };
        let s = Heard::from_parts(700.0, 12.6, 24.4, &t);
        assert_eq!((s.freq_hz, s.snr_db, s.wpm), (14_025_100, 13, 24));
        let s = Heard::from_parts(600.0, -3.6, -1.0, &t);
        assert_eq!((s.snr_db, s.wpm), (-4, 0));
        let s = Heard::from_parts(600.0, 1e9, 1e9, &t);
        assert_eq!((s.snr_db, s.wpm), (99, 99));
        let s = Heard::from_parts(f32::NAN, f32::NAN, f32::INFINITY, &t);
        assert_eq!((s.freq_hz, s.snr_db, s.wpm), (14_025_000, 0, 0));
    }
}
