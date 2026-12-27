//! The WWV app on the made-up radio, with made-up AM sound.

use app_wwv::Wwv;
use kit::fake::{with, Card};
use kit::sim::{file, mix, noise, Sim};

type S = Sim<Wwv, 16384>;

/// One minute's symbols (0 hole, 1 zero, 2 one, 3 marker), from the table in
/// NIST SP 432: 2026, day 360 (26 December), UT1 +0.1 s.
fn symbols(hour: u32, minute: u32) -> [u8; 60] {
    let mut f = [1u8; 60];
    f[0] = 0;
    for m in [9, 19, 29, 39, 49, 59] {
        f[m] = 3;
    }
    let mut put = |at: &[usize], digit: u32| {
        for (k, &s) in at.iter().enumerate() {
            if digit >> k & 1 == 1 {
                f[s] = 2;
            }
        }
    };
    put(&[4, 5, 6, 7], 6);
    put(&[51, 52, 53, 54], 2);
    put(&[10, 11, 12, 13], minute % 10);
    put(&[15, 16, 17], minute / 10);
    put(&[20, 21, 22, 23], hour % 10);
    put(&[25, 26], hour / 10);
    put(&[30, 31, 32, 33], 0);
    put(&[35, 36, 37, 38], 6);
    put(&[40, 41], 3);
    put(&[50], 1);
    put(&[56, 57, 58], 1);
    f
}

/// Minutes of WWV as an AM receiver gives it, 48 kHz: the 100 Hz code, the
/// second ticks and the 500 Hz tone of the voice minutes.
fn station(hour: u32, minute: u32, minutes: u32, amp: f64) -> Vec<i16> {
    let mut out = vec![];
    let w = 2.0 * std::f64::consts::PI / 48_000.0;
    for m in 0..minutes {
        for (s, &sym) in symbols(hour, minute + m).iter().enumerate() {
            let on = [0.0, 0.170, 0.470, 0.770][sym as usize];
            for n in 0..48_000 {
                let (t, x) = (n as f64 / 48_000.0, n as f64 * w);
                let mut v = 0.0;
                if t >= 0.03 && t < 0.03 + on {
                    v += amp * (100.0 * x).sin();
                }
                if t < 0.005 {
                    v += 3.0 * amp * (1000.0 * x).sin();
                } else if (0.03..0.99).contains(&t) && s < 45 {
                    v += amp * (500.0 * x).sin();
                }
                out.push(v as i16);
            }
        }
    }
    out
}

fn open(hour: u8, minute: u8, sec: u8) -> S {
    with(|r| (r.clock.hour, r.clock.min, r.clock.sec) = (hour, minute, sec));
    let mut s = S::new();
    s.open();
    s
}

fn app(s: &mut S) -> &mut Wwv {
    // SAFETY: one thread here.
    unsafe { s.shell.app_for_tests() }
}

#[test]
fn reads_the_time_and_the_clocks_error() {
    // The station: 17:31:00 as the sound begins. The radio, in New York:
    // 12:31:03 and 0.4 s, so 3.4 s fast.
    let mut s = open(12, 31, 3);
    s.phase = 28_800;
    s.button(2);
    s.hear(&mix(&station(17, 31, 3, 4000.0), &noise(180.0, 600.0, 3)));
    let (off, zone) = app(&mut s).offset().expect("read");
    assert_eq!(zone, -20);
    assert!((off - 34).abs() <= 1, "{off} tenths");
    assert!(
        s.shell.status_for_tests().contains("TIMES IN A ROW"),
        "{}",
        s.shell.status_for_tests()
    );
    s.page("wwv_read");
    s.button(5);
    let line = String::from_utf8(file("SBXWWV.TXT").unwrap()).unwrap();
    assert!(line.starts_with("2026-12-26 17:3"), "{line}");
    assert!(line.contains(" UTC 10.000.00 RADIO CLOCK +3."), "{line}");
    assert!(line.ends_with("UTC-05:00\r\n"), "{line}");
    s.help();
    s.page("wwv_help");
    s.exit();
    assert_eq!(with(|r| r.freq), 7_100_000);
}

#[test]
fn a_slow_and_a_right_clock() {
    let sound = station(17, 31, 2, 4000.0);
    let mut s = open(18, 30, 50);
    s.hear(&sound);
    let (off, zone) = app(&mut s).offset().expect("read");
    assert_eq!(zone, 4);
    assert!((off + 100).abs() <= 1, "{off}");
    s.page("wwv_slow");
    let mut s = open(17, 31, 0);
    s.hear(&sound);
    let (off, _) = app(&mut s).offset().expect("read");
    assert!(off.abs() <= 1, "{off}");
    s.page("wwv_right");
}

#[test]
fn noise_and_silence_give_no_time() {
    let mut s = open(12, 0, 0);
    s.hear(&noise(150.0, 3000.0, 9));
    assert!(app(&mut s).offset().is_none());
    s.hear(&vec![0; 48_000 * 10]);
    assert!(app(&mut s).offset().is_none());
    assert!(s.shell.status_for_tests().starts_with("LISTENING"));
    s.page("wwv_none");
    // Nothing read, nothing to save.
    s.button(5);
    assert!(file("SBXWWV.TXT").is_none());
}

#[test]
fn the_wrong_sample_rate_gives_a_message_and_no_time() {
    let mut s = open(12, 0, 0);
    s.speed = 44_100;
    s.hear(&station(17, 31, 3, 4000.0));
    assert!(s.shell.status_for_tests().starts_with("WRONG SOUND SPEED"));
    assert!(app(&mut s).offset().is_none());
}

#[test]
fn a_full_card_is_said_and_the_time_stays() {
    let mut s = open(12, 31, 0);
    s.hear(&station(17, 31, 2, 4000.0));
    with(|r| r.card = Card::Room(10));
    s.button(5);
    assert!(s.shell.status_for_tests().contains("CARD FULL"));
    s.page("wwv_card_full");
    assert!(app(&mut s).offset().is_some());
    with(|r| r.card = Card::Good);
    s.button(5);
    assert!(!s.shell.status_for_tests().contains("CARD"));
}
