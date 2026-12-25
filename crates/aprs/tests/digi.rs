//! The digipeater repeats what it should, counts hops down, and refuses the rest.
use aprs::ax25::{encode_ui, Addr, Frame};
use aprs::digi::{Digipeater, Mode, DUPE_SECONDS};

fn a(s: &str) -> Addr {
    Addr::parse(s).unwrap()
}

fn ui(src: &str, path: &[&str], info: &[u8]) -> Vec<u8> {
    let digis: Vec<Addr> = path.iter().map(|p| a(p)).collect();
    let mut b = [0u8; 300];
    let n = encode_ui(&a("APRS"), &a(src), &digis, info, &mut b).unwrap();
    b[..n].to_vec()
}

fn path_of(frame: &[u8]) -> Vec<String> {
    let f = Frame::decode(frame).unwrap();
    (0..f.n_digis)
        .map(|i| format!("{}{}", f.digis[i], if f.digis[i].flag { "*" } else { "" }))
        .collect()
}

fn digi(mode: Mode) -> Digipeater {
    let mut d = Digipeater::new(a("W1BAW-3"));
    d.enabled = true;
    d.mode = mode;
    d
}

fn run(d: &mut Digipeater, frame: &[u8], now: u32) -> Option<Vec<u8>> {
    let mut out = [0u8; 400];
    d.process(frame, now, &mut out).map(|n| out[..n].to_vec())
}

#[test]
fn off_by_default() {
    let mut d = Digipeater::new(a("W1BAW-3"));
    assert!(run(&mut d, &ui("K1ABC", &["WIDE1-1"], b"x"), 100).is_none());
}

#[test]
fn fill_in_repeats_wide1_1_and_marks_it_used_after_itself() {
    let mut d = digi(Mode::FillIn);
    let out = run(
        &mut d,
        &ui(
            "K1ABC-9",
            &["WIDE1-1", "WIDE2-1"],
            b"!4903.50N/07201.75W-hi",
        ),
        100,
    )
    .unwrap();
    // Our call in front, used; WIDE1 counted to 0 and used; WIDE2-1 untouched.
    assert_eq!(path_of(&out), ["W1BAW-3*", "WIDE1*", "WIDE2-1"]);
    let f = Frame::decode(&out).unwrap();
    assert_eq!(f.info, b"!4903.50N/07201.75W-hi");
    assert_eq!(f.src.call_str(), "K1ABC");
    // A fill-in does not handle WIDE2-2.
    assert!(run(&mut d, &ui("K1ABC-9", &["WIDE2-2"], b"y"), 100).is_none());
}

#[test]
fn wide_mode_counts_hops_down_and_refuses_floods() {
    let mut d = digi(Mode::Wide);
    let out = run(&mut d, &ui("K1ABC", &["WIDE2-2"], b"a"), 100).unwrap();
    assert_eq!(path_of(&out), ["W1BAW-3*", "WIDE2-1"]);
    let out = run(&mut d, &ui("K1ABC", &["WIDE1*", "WIDE2-1"], b"b"), 100).unwrap();
    assert_eq!(path_of(&out), ["WIDE1*", "W1BAW-3*", "WIDE2*"]);
    // WIDE7-7 asks for too much; so does WIDE2-3 (more hops left than hops).
    assert!(run(&mut d, &ui("K1ABC", &["WIDE7-7"], b"c"), 100).is_none());
    assert!(run(&mut d, &ui("K1ABC", &["WIDE2-3"], b"d"), 100).is_none());
    // Nothing left to do on a finished path, or no path at all.
    assert!(run(&mut d, &ui("K1ABC", &["WIDE2*"], b"e"), 100).is_none());
    assert!(run(&mut d, &ui("K1ABC", &[], b"f"), 100).is_none());
}

#[test]
fn our_own_call_in_the_path_is_used_without_inserting_anything() {
    let mut d = digi(Mode::FillIn);
    let out = run(&mut d, &ui("K1ABC", &["W1BAW-3", "WIDE2-1"], b"x"), 100).unwrap();
    assert_eq!(path_of(&out), ["W1BAW-3*", "WIDE2-1"]);
    // Someone else's call is not ours to repeat.
    assert!(run(&mut d, &ui("K1ABC", &["N0CALL-1"], b"y"), 100).is_none());
}

#[test]
fn a_frame_is_repeated_once_in_thirty_seconds_and_never_our_own() {
    let mut d = digi(Mode::Wide);
    let f = ui("K1ABC", &["WIDE2-2"], b"same");
    assert!(run(&mut d, &f, 100).is_some());
    assert!(
        run(&mut d, &f, 100 + DUPE_SECONDS - 1).is_none(),
        "duplicate"
    );
    assert!(
        run(&mut d, &f, 100 + DUPE_SECONDS).is_some(),
        "forgotten after the window"
    );
    // Different text is a different frame.
    assert!(run(&mut d, &ui("K1ABC", &["WIDE2-2"], b"other"), 101).is_some());
    // Our own transmissions are never repeated.
    assert!(run(&mut d, &ui("W1BAW-3", &["WIDE2-2"], b"mine"), 200).is_none());
}

#[test]
fn the_duplicate_ring_keeps_a_busy_channels_frames_for_the_whole_window() {
    // On a busy channel many distinct frames arrive inside one 30 s window.
    // If the ring is too small the earliest is evicted while still inside its
    // window, so it is repeated a second time and, with another digipeater,
    // can loop. Feed more than the old 24-entry ring's worth of distinct
    // frames, then the earliest must still be seen as a duplicate.
    let mut d = digi(Mode::Wide);
    let first = ui("K1ABC", &["WIDE2-2"], b"f0");
    assert!(run(&mut d, &first, 100).is_some());
    for i in 1..40 {
        let info = format!("f{i}");
        assert!(
            run(&mut d, &ui("K1ABC", &["WIDE2-2"], info.as_bytes()), 100).is_some(),
            "distinct frame {i} should repeat"
        );
    }
    assert!(
        run(&mut d, &first, 100 + DUPE_SECONDS - 1).is_none(),
        "the earliest frame was forgotten inside its window: the ring is too small"
    );
}

#[test]
fn a_full_path_cannot_grow_and_non_ui_frames_are_ignored() {
    let mut d = digi(Mode::Wide);
    let eight = [
        "A1A*", "B2B*", "C3C*", "D4D*", "E5E*", "F6F*", "G7G*", "WIDE2-1",
    ];
    assert!(
        run(&mut d, &ui("K1ABC", &eight, b"x"), 100).is_none(),
        "no room to add our call"
    );
    // An I frame (control 0x00) is not for the digipeater.
    let mut f = ui("K1ABC", &["WIDE1-1"], b"x");
    let ctl = 14 + 7; // after dst, src and the one digipeater
    f[ctl] = 0x00;
    assert!(run(&mut d, &f, 100).is_none());
}
