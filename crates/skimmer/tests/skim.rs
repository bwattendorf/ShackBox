//! The skimmer on synthetic band audio: many stations at once, close
//! together, in noise, drifting; noise and carriers alone; busted calls.
mod common;
use common::*;
use skimmer::{Skimmer, Spot, FS};

fn show(spots: &[Spot]) -> String {
    spots
        .iter()
        .map(|s| {
            format!(
                "{} {:.1}Hz {:.0}wpm {:.1}dB {}ms",
                s.call(),
                s.offset_hz,
                s.wpm,
                s.snr_db,
                s.t_ms
            )
        })
        .collect::<Vec<_>>()
        .join("\n")
}

/// Each station spotted exactly once, at its offset (within `hz_tol`) and
/// speed (within 15%), and nothing else spotted.
fn check(st: &[Station], spots: &[Spot], hz_tol: f64) {
    let all = show(spots);
    for s in st {
        let mine: Vec<&Spot> = spots.iter().filter(|p| p.call() == s.call).collect();
        assert_eq!(
            mine.len(),
            1,
            "{} spotted {} times:\n{all}",
            s.call,
            mine.len()
        );
        let p = mine[0];
        let t = p.t_ms as f64 / 1000.0;
        let hz = s.hz + s.drift * t;
        assert!(
            (p.offset_hz as f64 - hz).abs() < hz_tol,
            "{} at {} Hz, sent at {hz}:\n{all}",
            s.call,
            p.offset_hz
        );
        assert!(
            ((p.wpm - s.wpm) / s.wpm).abs() < 0.15,
            "{} at {} WPM, sent at {}:\n{all}",
            s.call,
            p.wpm,
            s.wpm
        );
    }
    assert_eq!(spots.len(), st.len(), "extra spots:\n{all}");
}

fn snr_of(amp: f64, ref_amp: f64, ref_snr: f64) -> f64 {
    ref_snr + 20.0 * (amp / ref_amp).log10()
}

#[test]
fn eight_stations_at_once() {
    let st = [
        Station::cq("W1ABC", 450.0, 15.0, 3000.0, 0.0),
        Station::cq("K2XYZ", 700.0, 20.0, 1500.0, 1.3),
        Station::cq("N3QQ", 900.0, 25.0, 5000.0, 0.4),
        Station::cq("VE3ABC", 1180.0, 30.0, 2000.0, 2.1),
        Station::cq("G4ZZZ", 1400.0, 35.0, 1200.0, 0.8),
        Station::cq("DL1ABC", 1650.0, 18.0, 4000.0, 3.0),
        Station::cq("JA1XX", 1900.0, 28.0, 2500.0, 1.7),
        Station::cq("2E0ABC", 2300.0, 22.0, 1800.0, 0.2),
    ];
    let audio = band(&st, 45.0, sigma_for(1200.0, 20.0), 11);
    let spots = skim(&audio);
    eprintln!("{}", show(&spots));
    check(&st, &spots, 3.0);
    // The SNR estimates: each within 6 dB of the truth (a busy band of
    // strong keyed signals lifts the floor a little), and in the right
    // order.
    let mut pairs: Vec<(f64, f64)> = st
        .iter()
        .map(|s| {
            let p = spots
                .iter()
                .find(|p| p.call() == s.call)
                .map_or(-99.0, |p| p.snr_db as f64);
            (snr_of(s.amp, 1200.0, 20.0), p)
        })
        .collect();
    for &(t, e) in &pairs {
        assert!((t - e).abs() < 6.0, "SNR {e:.1} for {t:.1}");
    }
    pairs.sort_by(|a, b| a.0.total_cmp(&b.0));
    let rising = pairs.windows(2).filter(|w| w[1].1 > w[0].1 - 1.0).count();
    assert!(rising >= pairs.len() - 2, "SNR order {pairs:?}");
}

#[test]
fn one_station_snr_estimate() {
    for snr in [10.0, 20.0, 30.0] {
        let st = [Station::cq("W1ABC", 1000.0, 20.0, 2000.0, 0.0)];
        let audio = band(&st, 25.0, sigma_for(2000.0, snr), 5);
        let spots = skim(&audio);
        assert_eq!(spots.len(), 1, "{}", show(&spots));
        let e = spots[0].snr_db as f64;
        eprintln!("SNR {snr} dB: estimated {e:.1}");
        assert!((e - snr).abs() < 2.0, "{e} for {snr}");
    }
}

/// Pairs of stations 50, 75 and 100 Hz apart, at equal and unequal levels.
#[test]
fn close_stations_kept_apart() {
    for (sep, wpm2, amp2) in [
        (50.0, 25.0, 2000.0),
        (50.0, 18.0, 1000.0),
        (75.0, 30.0, 2000.0),
        (75.0, 20.0, 1000.0),
        (100.0, 22.0, 2000.0),
        (100.0, 32.0, 700.0),
    ] {
        let st = [
            Station::cq("W1ABC", 1000.0, 20.0, 2000.0, 0.0),
            Station::cq("K9ZZ", 1000.0 + sep, wpm2, amp2, 0.7),
        ];
        let audio = band(&st, 40.0, sigma_for(2000.0, 25.0), 3);
        let spots = skim(&audio);
        eprintln!("{sep} Hz apart, second at {amp2}:\n{}", show(&spots));
        check(&st, &spots, 4.0);
    }
}

#[test]
fn noise_alone_spots_nothing() {
    for seed in 1..4 {
        let audio = band(&[], 60.0, 300.0, seed);
        let spots = skim(&audio);
        assert!(spots.is_empty(), "{}", show(&spots));
    }
}

#[test]
fn steady_carriers_spot_nothing() {
    // Carriers: stations whose key never lifts (one long mark).
    let mut st = Vec::new();
    for (i, hz) in [600.0, 1234.0, 2000.0].into_iter().enumerate() {
        let mut s = Station::cq("X", hz, 20.0, 3000.0 + 1000.0 * i as f64, 0.0);
        s.text = "T".into();
        s.wpm = 5.0;
        s.pause = 0.0;
        st.push(s);
    }
    // At 5 WPM a dah is 0.72 s: make it continuous by keying many in a row
    // with no gaps between repeats, which still leaves a 0.24 s gap each.
    // So use a plain tone instead.
    let len = 60 * FS as usize;
    let mut r = Rng(9);
    let audio: Vec<i16> = (0..len)
        .map(|i| {
            let t = i as f64 / FS as f64;
            let v: f64 = st
                .iter()
                .map(|s| s.amp * (2.0 * std::f64::consts::PI * s.hz * t).sin())
                .sum();
            (v + 300.0 * r.gauss()).clamp(-32767.0, 32767.0) as i16
        })
        .collect();
    let spots = skim(&audio);
    assert!(spots.is_empty(), "{}", show(&spots));
}

/// A call heard once (busted, or just once) is not spotted; the same
/// call heard in two separate calls is.
#[test]
fn a_call_seen_once_is_not_spotted() {
    let mut once = Station::cq("W1ABX", 800.0, 22.0, 2000.0, 0.5);
    once.text = "CQ DE W1ABX K".into();
    once.pause = 100.0; // sends once
    let mut twice = Station::cq("K1ZZ", 1500.0, 22.0, 2000.0, 0.5);
    twice.text = "CQ DE K1ZZ K".into();
    twice.pause = 4.0; // sends again 4 s later
    let audio = band(&[once, twice], 30.0, sigma_for(2000.0, 25.0), 4);
    let spots = skim(&audio);
    eprintln!("{}", show(&spots));
    assert!(
        spots.iter().all(|s| s.call() != "W1ABX"),
        "{}",
        show(&spots)
    );
    assert_eq!(spots.iter().filter(|s| s.call() == "K1ZZ").count(), 1);
}

/// Copy that changes between sightings (a busted letter) is not spotted
/// either: each version is seen once.
#[test]
fn two_different_copies_are_not_a_spot() {
    let mut a = Station::cq("W1ABC", 800.0, 22.0, 2000.0, 0.5);
    a.text = "CQ DE W1ABC K".into();
    a.pause = 100.0;
    let mut b = Station::cq("W1ABD", 800.0, 22.0, 2000.0, 5.5);
    b.text = "CQ DE W1ABD K".into();
    b.pause = 100.0;
    let audio = band(&[a, b], 20.0, sigma_for(2000.0, 25.0), 4);
    let spots = skim(&audio);
    assert!(spots.is_empty(), "{}", show(&spots));
}

/// A station calling for a long time is spotted once, not every CQ.
#[test]
fn spotted_once_per_ten_minutes() {
    let st = [Station::cq("N0XX", 1300.0, 25.0, 2000.0, 0.0)];
    let audio = band(&st, 90.0, sigma_for(2000.0, 20.0), 8);
    let spots = skim(&audio);
    assert_eq!(spots.len(), 1, "{}", show(&spots));
}

/// Drifting stations are followed: spotted once, at the frequency they
/// had reached, and the channel is still on them at the end.
#[test]
fn drift_followed() {
    let mut a = Station::cq("W1ABC", 900.0, 20.0, 2000.0, 0.0);
    a.drift = 0.25; // 15 Hz a minute
    let mut b = Station::cq("K2XYZ", 1700.0, 28.0, 2000.0, 1.0);
    b.drift = -1.0; // 60 Hz a minute
    let secs = 60.0;
    let st = [a, b];
    let audio = band(&st, secs, sigma_for(2000.0, 20.0), 6);
    let mut sk = Box::new(Skimmer::new());
    sk.reset();
    let mut spots = Vec::new();
    for c in audio.chunks(120) {
        sk.push(c);
        while let Some(s) = sk.spot() {
            spots.push(s);
        }
    }
    eprintln!("{}", show(&spots));
    check(&st, &spots, 4.0);
    for s in &st {
        let end = s.hz + s.drift * secs;
        let on = (0..skimmer::CHANNELS)
            .filter_map(|i| sk.channel(i))
            .any(|c| (c.offset_hz as f64 - end).abs() < 4.0);
        assert!(on, "{} not followed to {end} Hz", s.call);
    }
}

/// Spots against SNR (in 500 Hz) for four stations at 18-30 WPM, three
/// noise seeds each. Prints the table; checks that everything is spotted
/// from 12 dB, that the count does not fall as the SNR rises, and that no
/// wrong call is ever spotted.
#[test]
fn noise_sweep() {
    let calls = ["W1ABC", "K2XYZ", "VE3QQ", "G4ABC"];
    let mut table = Vec::new();
    for snr in [-3.0, 0.0, 1.0, 2.0, 3.0, 6.0, 8.0, 10.0, 12.0, 15.0, 20.0] {
        let mut good = 0;
        let mut wrong = 0;
        for seed in 1..=3u64 {
            let st = [
                Station::cq(calls[0], 500.0, 18.0, 2000.0, 0.0),
                Station::cq(calls[1], 900.0, 22.0, 2000.0, 0.6),
                Station::cq(calls[2], 1500.0, 26.0, 2000.0, 1.1),
                Station::cq(calls[3], 2100.0, 30.0, 2000.0, 0.3),
            ];
            let audio = band(&st, 40.0, sigma_for(2000.0, snr), 100 + seed);
            for s in skim(&audio) {
                let ok = st
                    .iter()
                    .any(|t| t.call == s.call() && (t.hz - s.offset_hz as f64).abs() < 5.0);
                if ok {
                    good += 1;
                } else {
                    wrong += 1;
                    eprintln!("wrong at {snr} dB: {}", show(&[s]));
                }
            }
        }
        eprintln!("SNR {snr:>4} dB: {good:>2}/12 spotted, {wrong} wrong");
        table.push((snr, good, wrong));
    }
    for &(snr, good, wrong) in &table {
        assert_eq!(wrong, 0, "wrong spots at {snr} dB");
        if snr >= 12.0 {
            assert_eq!(good, 12, "at {snr} dB");
        }
    }
    for w in table.windows(2) {
        assert!(
            w[1].1 + 1 >= w[0].1,
            "spots fell from {} to {} dB",
            w[0].0,
            w[1].0
        );
    }
}

/// More signals than channels: no more than CHANNELS followed at once,
/// nothing goes wrong, and every spot is a real station at its offset.
#[test]
fn more_signals_than_channels() {
    const CALLS: [&str; 20] = [
        "W1AA", "W2BB", "W3CC", "W4DD", "W5EE", "W6FF", "W7GG", "W8HH", "W9II", "W0JJ", "K1KK",
        "K2LL", "K3MM", "K4NN", "K5OO", "K6PP", "K7QQ", "K8RR", "K9SS", "K0TT",
    ];
    let st: Vec<Station> = CALLS
        .iter()
        .enumerate()
        .map(|(i, c)| {
            Station::cq(
                c,
                400.0 + 115.0 * i as f64,
                20.0 + (i % 5) as f32 * 3.0,
                2000.0,
                0.1 * i as f64,
            )
        })
        .collect();
    let audio = band(&st, 40.0, sigma_for(2000.0, 25.0), 12);
    let mut sk = Box::new(Skimmer::new());
    sk.reset();
    let mut spots = Vec::new();
    let mut most = 0;
    for c in audio.chunks(1200) {
        sk.push(c);
        while let Some(s) = sk.spot() {
            spots.push(s);
        }
        most = most.max(
            (0..skimmer::CHANNELS)
                .filter(|&i| sk.channel(i).is_some())
                .count(),
        );
    }
    eprintln!("{} spots, {most} channels at most", spots.len());
    assert!(most <= skimmer::CHANNELS);
    assert!(spots.len() >= skimmer::CHANNELS - 2, "{}", show(&spots));
    for s in &spots {
        let ok = st
            .iter()
            .any(|t| t.call == s.call() && (t.hz - s.offset_hz as f64).abs() < 4.0);
        assert!(ok, "wrong spot {}", show(&[*s]));
    }
}

/// The receiver's static size (reported in docs/cloud/skimmer.md).
#[test]
fn size() {
    let n = std::mem::size_of::<Skimmer>();
    eprintln!("Skimmer: {n} bytes");
    assert!(n < 96 * 1024, "{n}");
}

/// The reported speed, one station at a time at 20 dB SNR, within 4% of
/// what it sends, and the speeds not high on the whole. The 20 ms channel
/// sum shortens marks and lengthens gaps, so the decoder's own speed reads
/// 4-8% high from 22 WPM up; the skimmer takes that back (3cfdd7db). The
/// 15% the other tests allow let it through.
#[test]
fn speed_reported_as_sent() {
    let mut sum = 0.0f32;
    let speeds = [22.0f32, 28.0, 32.0, 35.0];
    for (i, wpm) in speeds.into_iter().enumerate() {
        let st = [Station::cq("W1ABC", 1000.0, wpm, 2000.0, 0.3)];
        let audio = band(&st, 30.0, sigma_for(2000.0, 20.0), 100 + i as u64);
        let spots = skim(&audio);
        assert_eq!(spots.len(), 1, "{wpm} WPM:\n{}", show(&spots));
        let got = spots[0].wpm;
        let err = (got - wpm) / wpm;
        eprintln!("{wpm} WPM sent: {got:.2} reported ({:+.1}%)", 100.0 * err);
        assert!(err.abs() < 0.04, "{wpm} WPM sent, {got:.2} reported");
        sum += err;
    }
    let mean = sum / speeds.len() as f32;
    assert!(
        mean.abs() < 0.03,
        "the speeds {:+.1}% off on the whole",
        100.0 * mean
    );
}
