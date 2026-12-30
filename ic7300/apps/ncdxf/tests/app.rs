//! The beacon app on the made-up radio.

use app_ncdxf::Ncdxf;
use kit::fake::with;
use kit::sim::Sim;

type S = Sim<Ncdxf, 4096>;

fn open(hour: u8, min: u8, sec: u8) -> S {
    with(|r| (r.clock.hour, r.clock.min, r.clock.sec) = (hour, min, sec));
    let mut s = S::new();
    s.open();
    s
}

#[test]
fn follows_a_station_up_the_bands_and_gives_the_dial_back() {
    let mut s = open(12, 0, 0);
    let was = with(|r| r.freq);
    s.hear(&vec![0; 48_000 * 2]);
    s.button(5);
    let mut seen = vec![with(|r| r.freq)];
    for _ in 0..600 {
        s.hear(&vec![0; 4_800]);
        let f = with(|r| r.freq);
        if seen.last() != Some(&f) {
            seen.push(f);
        }
    }
    assert_eq!(
        &seen[..6],
        &[14_100_000, 18_110_000, 21_150_000, 24_930_000, 28_200_000, 14_100_000]
    );
    s.page("ncdxf_follow");
    s.help();
    s.page("ncdxf_help");
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
