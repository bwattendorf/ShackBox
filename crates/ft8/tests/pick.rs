use ft8::pick::*;
use ft8::qso::{Sequencer, State};

const ME: &str = "W9XYZ";

fn h(text: &'static str, snr_db: i32, freq_hz: u16, odd: bool) -> Heard<'static> {
    Heard {
        text,
        snr_db,
        freq_hz,
        odd,
    }
}

fn prefs() -> Prefs<'static> {
    Prefs {
        me: ME,
        min_snr_db: -24,
        dx_ok: false,
        directed_ok: false,
        cq_ok: true,
    }
}

fn never(_: &str, _: Option<&str>) -> Worked {
    Worked::default()
}

#[test]
fn a_station_calling_me_comes_first() {
    let heard = [
        h("CQ K1ABC FN42", 10, 1000, false),
        h("W9XYZ K2DEF FN31", -15, 1500, true),
        h("W9XYZ K3GHI -07", -5, 1700, true),
        h("CQ K4JKL EM73", 5, 900, false),
    ];
    let c = choose(&heard, &prefs(), never).unwrap();
    assert_eq!(
        (c.index, c.kind, c.call.as_str()),
        (2, Kind::CallingMe, "K3GHI")
    );
    assert!(!c.tx_odd, "answer in the other parity");
    assert_eq!(c.grid.as_str(), "");
}

#[test]
fn replies_to_finished_exchanges_are_not_calls() {
    let heard = [
        h("W9XYZ K2DEF RR73", 0, 1500, true),
        h("W9XYZ K2DEF 73", 0, 1500, true),
        h("W9XYZ K2DEF RRR", 0, 1500, true),
    ];
    assert!(choose(&heard, &prefs(), never).is_none());
}

#[test]
fn cq_scoring_prefers_new_grids_then_new_calls_then_snr() {
    let heard = [
        h("CQ K1ABC FN42", 0, 1000, false), // worked before (other band), grid worked here
        h("CQ K2DEF FN31", -10, 1200, false), // new grid here
        h("CQ K3GHI FN42", 5, 1400, true),  // never worked, grid worked here
    ];
    let worked = |call: &str, grid: Option<&str>| Worked {
        call_on_band: false,
        call_ever: call == "K1ABC",
        grid_on_band: grid == Some("FN42"),
    };
    let c = choose(&heard, &prefs(), worked).unwrap();
    // Scores: K1ABC 0, K2DEF -10+10+20 = 20, K3GHI 5+10 = 15.
    assert_eq!(
        (c.call.as_str(), c.score, c.grid.as_str()),
        ("K2DEF", 20, "FN31")
    );
    assert!(c.tx_odd);
}

#[test]
fn dupes_weak_hashed_self_and_bad_calls_are_skipped() {
    let heard = [
        h("CQ K1ABC FN42", 10, 1000, false),
        h("CQ K5XYZ EM10", -26, 1000, false),
        h("CQ <...> FN42", 10, 1000, false),
        h("CQ W9XYZ FN42", 10, 1000, false),
        h("CQ K6 FN42", 10, 1000, false),
        h("CQ K7AAA FN42 extra", 10, 1000, false),
        h("CQ K8BBB XX99", 10, 1000, false),
    ];
    let dupe = |call: &str, _: Option<&str>| Worked {
        call_on_band: call == "K1ABC",
        ..Default::default()
    };
    assert!(choose(&heard, &prefs(), dupe).is_none());
}

#[test]
fn directed_cqs() {
    let heard = [
        h("CQ DX JA1XYZ PM95", 0, 800, false),
        h("CQ POTA K1ABC EN52", -3, 900, false),
        h("CQ 123 K0ABC EN34", -1, 950, false),
    ];
    assert!(choose(&heard, &prefs(), never).is_none());
    let mut p = prefs();
    p.directed_ok = true;
    let c = choose(&heard, &p, never).unwrap();
    assert_eq!(c.call.as_str(), "K0ABC");
    p.dx_ok = true;
    let c = choose(&heard, &p, never).unwrap();
    assert_eq!(c.call.as_str(), "JA1XYZ");
    // CQ without a grid.
    let c = choose(&[h("CQ K1ABC", -3, 900, true)], &prefs(), never).unwrap();
    assert_eq!((c.call.as_str(), c.grid.as_str()), ("K1ABC", ""));
    // Only calls to me when CQs are off.
    let mut p = prefs();
    p.cq_ok = false;
    assert!(choose(&[h("CQ K1ABC FN42", 9, 900, true)], &p, never).is_none());
}

#[test]
fn the_choice_drives_the_sequencer() {
    // Answer a CQ.
    let heard = [h("CQ K1ABC FN42", -8, 1000, false)];
    let c = choose(&heard, &prefs(), never).unwrap();
    let mut s = Sequencer::new(ME, "JJ00");
    s.answer(c.call.as_str(), c.snr_db);
    assert_eq!(s.next_tx().unwrap().as_str(), "K1ABC W9XYZ JJ00");
    // Someone answering our CQ: the picked message is handed to `hear`.
    let mut s = Sequencer::new(ME, "JJ00");
    s.call_cq();
    let heard = [
        h("W9XYZ K2DEF FN31", -12, 1500, true),
        h("W9XYZ K3GHI FN20", -2, 1700, true),
    ];
    let c = choose(&heard, &prefs(), never).unwrap();
    assert!(s.hear(heard[c.index].text, c.snr_db));
    assert_eq!(s.state(), State::SendReport);
    assert_eq!(s.partner(), "K3GHI");
    assert_eq!(s.next_tx().unwrap().as_str(), "K3GHI W9XYZ -02");
}

#[test]
fn clear_frequency() {
    let heard = [
        h("", 0, 300, false),
        h("", 0, 1000, false),
        h("", 0, 1100, false),
        h("", 0, 2000, false),
    ];
    // Gaps (guard 20): 200-280? lo 200: [280..370] busy, [980..1070],
    // [1080..1170], [1980..2070]; widest is 1170..1980.
    let f = clear_freq(&heard, 200, 2500, 20).unwrap();
    assert!((1170..=1930).contains(&f), "{f}");
    assert!((i32::from(f) - (1170 + (1980 - 1170 - 50) / 2)).abs() <= 1);
    // Nothing heard: the middle of the band.
    assert_eq!(clear_freq(&[], 200, 2800, 20), Some(200 + (2600 - 50) / 2));
    // Fully busy.
    let packed: Vec<Heard> = (0..40).map(|k| h("", 0, 200 + 60 * k, false)).collect();
    assert_eq!(clear_freq(&packed, 200, 2500, 10), None);
    assert_eq!(clear_freq(&[], 500, 520, 10), None);
    // A gap is never closer than the guard to a signal.
    let mut s: u64 = 3;
    for _ in 0..2000 {
        let mut hs = vec![];
        for _ in 0..(s % 30) {
            s = s
                .wrapping_mul(6364136223846793005)
                .wrapping_add(1442695040888963407);
            hs.push(h("", 0, 200 + ((s >> 33) % 2600) as u16, false));
        }
        if let Some(f) = clear_freq(&hs, 200, 2900, 25) {
            assert!((200..=2850).contains(&f));
            for x in &hs {
                let (a, b) = (x.freq_hz.saturating_sub(25), x.freq_hz + 75);
                assert!(f + 50 <= a || f >= b, "{f} overlaps {}", x.freq_hz);
            }
        }
    }
}
