//! Schedule properties over whole years and random made-up nets.

use netfinder::sched::{next_start, on_at, Meeting};
use netfinder::{zones, Book, Net, Repeat, Text, TzSel, Zone, LAST_WEEK};
use tz::rules::{days_from_civil, offset_at};
use tz::Rule;

const UTC: Zone = Zone {
    std_min: 0,
    rule: Rule::None,
};

/// A daily local-time net starts at its wall-clock time every day of three
/// years in every named zone, DST change-over days included.
#[test]
fn daily_local_net_keeps_its_wall_clock_time() {
    for id in 1..=zones::NAMED.len() as u8 {
        let z = zones::zone(id).unwrap();
        let net = Net {
            name: Text::new(b"Made-up Daily"),
            freq_hz: 7_200_000,
            repeat: Repeat::Daily,
            start_min: 21 * 60 + 15,
            tz: TzSel::Named(id),
            ..Net::EMPTY
        };
        let mut from = days_from_civil(2026, 1, 1) * 86_400;
        let end = days_from_civil(2029, 1, 1) * 86_400;
        let mut days = 0;
        while from < end {
            let s = next_start(&net, from, UTC).unwrap();
            let local = s + i64::from(offset_at(z, s).minutes) * 60;
            assert_eq!(
                local.rem_euclid(86_400),
                (21 * 60 + 15) * 60,
                "zone {id} at {s}"
            );
            let gap = s - from;
            assert!((0..=25 * 3600).contains(&gap), "zone {id}: gap {gap}");
            from = s + 1;
            days += 1;
        }
        assert!((1095..=1097).contains(&days), "zone {id}: {days}");
    }
}

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
}

fn random_net(r: &mut Rng) -> Net {
    let repeat = match r.next() % 3 {
        0 => Repeat::Daily,
        1 => Repeat::Weekly(1 + (r.next() % 127) as u8),
        _ => Repeat::Monthly {
            weeks: 1 + (r.next() % 63) as u8,
            weekday: (r.next() % 7) as u8,
        },
    };
    let tz = match r.next() % 4 {
        0 => TzSel::Utc,
        1 => TzSel::Fixed((r.next() % 1681) as i16 - 840),
        2 => TzSel::Named(1 + (r.next() % zones::NAMED.len() as u64) as u8),
        _ => TzSel::Radio,
    };
    Net {
        name: Text::new(b"Random"),
        freq_hz: 1 + (r.next() % 500_000_000) as u32,
        repeat,
        start_min: (r.next() % 1440) as u16,
        dur_min: 1 + (r.next() % 1440) as u16,
        tz,
        ..Net::EMPTY
    }
}

#[test]
fn random_nets_answer_consistently() {
    let mut r = Rng(0x1234_5678_9abc_def1);
    let radio = Zone {
        std_min: -420,
        rule: Rule::Us,
    };
    for _ in 0..3000 {
        let n = random_net(&mut r);
        assert!(n.is_valid());
        let from = days_from_civil(2026, 1, 1) * 86_400 + (r.next() % (3 * 365 * 86_400)) as i64;
        let s = next_start(&n, from, radio).expect("meets within the horizon");
        assert!(s >= from);
        // Nothing starts between `from` and `s`.
        if s > from {
            assert_eq!(
                next_start(&n, from, radio),
                next_start(&n, s - 1, radio).filter(|&x| x >= from)
            );
        }
        // It is on at its start and at its last second, if no later start
        // takes over.
        assert!(on_at(&n, s, radio).is_some());
        let last = s + i64::from(n.dur_min) * 60 - 1;
        assert!(on_at(&n, last, radio).is_some());
    }
}

#[test]
fn upcoming_is_sorted_and_complete() {
    let mut r = Rng(0xfeed_beef_0bad_cafe);
    for _ in 0..50 {
        let mut b: Book<12> = Book::new();
        for i in 0..12 {
            let mut n = random_net(&mut r);
            n.name = Text::new(format!("Net {i}").as_bytes());
            b.add(n).unwrap();
        }
        let from = days_from_civil(2027, 3, 1) * 86_400;
        let mut out = [Meeting { net: 0, start: 0 }; 40];
        assert_eq!(b.upcoming(from, UTC, false, &mut out), 40);
        for w in out.windows(2) {
            assert!(w[0].start <= w[1].start);
        }
        // Each net's first start appears if it is before the last listed.
        let last = out[39].start;
        for (i, n) in b.nets().iter().enumerate() {
            let s = next_start(n, from, UTC).unwrap();
            if s < last {
                assert!(out.iter().any(|m| m.net == i && m.start == s));
            }
        }
    }
}

#[test]
fn last_and_fifth_weeks_agree() {
    // In a month with five Sundays the fifth is the last.
    let n5 = Net {
        name: Text::new(b"Fifth"),
        freq_hz: 1,
        repeat: Repeat::Monthly {
            weeks: 1 << 4,
            weekday: 0,
        },
        ..Net::EMPTY
    };
    let nl = Net {
        repeat: Repeat::Monthly {
            weeks: LAST_WEEK,
            weekday: 0,
        },
        ..n5
    };
    let mut from = days_from_civil(2026, 1, 1) * 86_400;
    for _ in 0..12 {
        let s5 = next_start(&n5, from, UTC).unwrap();
        // The last Sunday on or before s5 is s5 itself.
        let mut f = from;
        let mut sl = next_start(&nl, f, UTC).unwrap();
        while sl < s5 {
            f = sl + 1;
            sl = next_start(&nl, f, UTC).unwrap();
        }
        assert_eq!(sl, s5);
        from = s5 + 1;
    }
}
