//! SAME receiver tests on synthetic audio from the test-only transmitter.
//! Receive only; nothing on air, no real recording available.

mod common;
use common::*;

use nwrsame::message::Location;
use nwrsame::rx::{Event, Receiver};

const HDR: &str = "ZCZC-WXR-TOR-039173-139069+0030-1822115-KGRR/NWS-";

fn decode(audio: &[i16], rate: u32) -> Vec<Event> {
    let mut rx = Receiver::new(rate).expect("rate");
    let mut out = Vec::new();
    rx.push(audio, &mut |e, _| out.push(e));
    rx.flush(&mut |e, _| out.push(e));
    out
}

fn decode_filtered(audio: &[i16], rate: u32, counties: &[Location]) -> Vec<Event> {
    let mut rx = Receiver::new(rate).expect("rate");
    rx.set_counties(counties);
    let mut out = Vec::new();
    rx.push(audio, &mut |e, _| out.push(e));
    rx.flush(&mut |e, _| out.push(e));
    out
}

#[test]
fn clean_header_round_trip_every_rate() {
    for rate in [8000u32, 12_000, 16_000, 24_000] {
        let mut tx = Fsk::new(rate);
        tx.transmission(HDR.as_bytes());
        let ev = decode(&tx.to_i16(), rate);
        let alerts: Vec<_> = ev
            .iter()
            .filter_map(|e| match e {
                Event::Alert { header, .. } => Some(*header),
                _ => None,
            })
            .collect();
        assert_eq!(alerts.len(), 1, "one alert at {rate} Hz, got {ev:?}");
        let h = alerts[0];
        assert_eq!(&h.org, b"WXR");
        assert_eq!(&h.event, b"TOR");
        assert_eq!(h.loc_count, 2);
        assert_eq!(h.station(), b"KGRR/NWS");
        assert_eq!(h.purge_min, 30);
    }
}

#[test]
fn eom_round_trip() {
    let rate = 12_000;
    let mut tx = Fsk::new(rate);
    tx.transmission(b"NNNN");
    let ev = decode(&tx.to_i16(), rate);
    assert!(
        ev.iter().any(|e| matches!(e, Event::Eom)),
        "EOM expected, got {ev:?}"
    );
}

#[test]
fn header_then_tone_then_eom() {
    let rate = 12_000;
    let mut tx = Fsk::new(rate);
    tx.transmission(HDR.as_bytes());
    // The 1050 Hz attention tone is present during its part.
    let before = tx.samples().len();
    tx.tone1050(1.0);
    let during_start = before + rate as usize / 2; // mid-tone
    tx.silence(0.1);
    tx.transmission(b"NNNN");
    let audio = tx.to_i16();

    // The tone detector reports the tone mid-way through it.
    let mut rx = Receiver::new(rate).expect("rate");
    let mut tone_seen = false;
    for (i, &s) in audio.iter().enumerate() {
        rx.push(&[s], &mut |_, _| {});
        if i == during_start && rx.tone_on() {
            tone_seen = true;
        }
    }
    assert!(tone_seen, "1050 Hz tone should be detected while present");

    let ev = decode(&audio, rate);
    assert!(ev.iter().any(|e| matches!(e, Event::Alert { .. })));
    assert!(ev.iter().any(|e| matches!(e, Event::Eom)));
}

#[test]
fn two_of_three_vote_fixes_one_corrupt_burst() {
    let rate = 12_000;
    // Burst 2 has its event code mangled; bursts 1 and 3 are clean, so the
    // vote recovers the true header.
    let good = HDR.as_bytes().to_vec();
    let mut bad = good.clone();
    bad[7] = b'X'; // inside "TOR"
    bad[8] = b'X';
    let mut tx = Fsk::new(rate);
    tx.three(&good, &bad, &good);
    let ev = decode(&tx.to_i16(), rate);
    let alert = ev.iter().find_map(|e| match e {
        Event::Alert { header, .. } => Some(*header),
        _ => None,
    });
    let h = alert.expect("an alert despite one corrupt burst");
    assert_eq!(&h.event, b"TOR");
}

#[test]
fn single_clean_burst_alone_is_not_trusted() {
    let rate = 12_000;
    // Only one burst is sent: with no second copy to agree, nothing is
    // emitted (SAME has no checksum).
    let mut tx = Fsk::new(rate);
    tx.burst(HDR.as_bytes());
    tx.silence(0.1);
    let ev = decode(&tx.to_i16(), rate);
    assert!(
        !ev.iter().any(|e| matches!(e, Event::Alert { .. })),
        "a lone burst must not decode, got {ev:?}"
    );
}

#[test]
fn three_disagreeing_bursts_are_discarded() {
    let rate = 12_000;
    let a = HDR.as_bytes().to_vec();
    let mut b = a.clone();
    let mut c = a.clone();
    // Corrupt the event code differently in all three: no two agree there.
    b[7] = b'X';
    c[7] = b'Y';
    let mut tx = Fsk::new(rate);
    tx.three(&a, &b, &c);
    let ev = decode(&tx.to_i16(), rate);
    // Position 7 has no majority, so the voted header is malformed and
    // nothing is emitted; the triple is discarded.
    assert!(
        !ev.iter().any(|e| matches!(e, Event::Alert { .. })),
        "no majority on a key byte must not decode, got {ev:?}"
    );
    let mut rx = Receiver::new(rate).expect("rate");
    rx.push(&tx.to_i16(), &mut |_, _| {});
    assert!(rx.counts().discarded >= 1);
}

#[test]
fn county_filter() {
    let rate = 12_000;
    let mut tx = Fsk::new(rate);
    tx.transmission(HDR.as_bytes());
    let audio = tx.to_i16();

    // A county in the header: for_me true.
    let ev = decode_filtered(&audio, rate, &[Location(39173)]);
    let a = ev.iter().find_map(|e| match e {
        Event::Alert { for_me, .. } => Some(*for_me),
        _ => None,
    });
    assert_eq!(a, Some(true));

    // A county not in the header: for_me false (still emitted).
    let ev = decode_filtered(&audio, rate, &[Location(12086)]);
    let a = ev.iter().find_map(|e| match e {
        Event::Alert { for_me, .. } => Some(*for_me),
        _ => None,
    });
    assert_eq!(a, Some(false));
}

#[test]
fn noise_alone_decodes_nothing() {
    let rate = 12_000;
    let mut a = vec![0.0f64; rate as usize * 6]; // six seconds
    add_noise(&mut a, 8000.0, -5.0, rate, 99);
    let ev = decode(&to_i16(&a), rate);
    assert!(ev.is_empty(), "noise should decode nothing, got {ev:?}");
}

#[test]
fn snr_sweep() {
    // How far down the header still decodes. SAME is a robust, slow AFSK;
    // report the share decoded at each SNR (in a 1 kHz bandwidth).
    let rate = 12_000;
    let mut results = Vec::new();
    for &snr in &[20.0f64, 10.0, 6.0, 3.0, 0.0, -3.0] {
        let trials = 10;
        let mut ok = 0;
        for seed in 0..trials {
            let mut tx = Fsk::new(rate);
            tx.silence(0.05);
            tx.transmission(HDR.as_bytes());
            let mut a: Vec<f64> = tx.samples().to_vec();
            add_noise(&mut a, tx.amp, snr, rate, seed * 7 + 1);
            let ev = decode(&to_i16(&a), rate);
            if ev.iter().any(|e| {
                matches!(
                    e,
                    Event::Alert { header, .. } if &header.event == b"TOR" && header.loc_count == 2
                )
            }) {
                ok += 1;
            }
        }
        results.push((snr, ok, trials));
    }
    for (snr, ok, n) in &results {
        println!("SAME SNR {snr:>5} dB (1 kHz): {ok}/{n} headers decoded");
    }
    // It must decode reliably at good SNR and not regress silently. The SNR
    // is measured in a 1 kHz band; the per-bit band is about half that, so
    // decoding every trial down to 10 dB here is already well below where a
    // real NOAA Weather Radio signal sits. Below ~8 dB it is marginal, so
    // those rows are reported, not asserted.
    assert_eq!(
        results[0].1, results[0].2,
        "every trial should decode at 20 dB"
    );
    let at10 = results[1]; // 10 dB
    assert!(
        at10.1 >= 9,
        "should decode almost all at 10 dB, got {}/{}",
        at10.1,
        at10.2
    );
}

#[test]
fn clock_offset_still_decodes() {
    let rate = 12_000;
    for clock in [0.998, 1.0, 1.002] {
        let mut tx = Fsk::new(rate);
        tx.clock = clock;
        tx.transmission(HDR.as_bytes());
        let ev = decode(&tx.to_i16(), rate);
        assert!(
            ev.iter().any(|e| matches!(e, Event::Alert { .. })),
            "clock {clock} should still decode"
        );
    }
}
