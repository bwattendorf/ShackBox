//! The decoder fed levels (`from_levels` / `push_level`) instead of audio:
//! the same keying gives the same text, and noise-like levels give none.
use cw::decoder::Decoder;
use cw::keyer::Keyer;

/// Key state every 4 ms block for `text` at `wpm`, with a second of key-up
/// before and after.
fn blocks(text: &str, wpm: f32) -> Vec<bool> {
    let mut k = Keyer::new(250);
    k.set_speed(wpm, wpm, 50);
    k.send(text);
    let mut v = vec![false; 250];
    while k.busy() {
        v.push(k.tick());
    }
    v.extend(std::iter::repeat_n(false, 250));
    v
}

fn decode(levels: &[f32]) -> String {
    let mut d = Decoder::from_levels(0.004);
    let mut s = String::new();
    for &l in levels {
        d.push_level(l, &mut |t| s.push_str(t));
    }
    s.trim().to_string()
}

#[test]
fn keyed_levels_decode() {
    for wpm in [15.0, 20.0, 28.0] {
        let lv: Vec<f32> = blocks("CQ CQ DE K1ABC K1ABC K", wpm)
            .iter()
            .map(|&k| if k { 2000.0 } else { 20.0 })
            .collect();
        let got = decode(&lv);
        assert!(got.ends_with("DE K1ABC K1ABC K"), "{wpm} WPM: {got}");
    }
}

#[test]
fn steady_and_bad_levels_decode_nothing() {
    assert_eq!(decode(&vec![1000.0; 3000]), "");
    let mut lv = vec![f32::NAN; 100];
    lv.extend(vec![-5.0; 100]);
    lv.extend(vec![f32::INFINITY; 100]);
    assert_eq!(decode(&lv), "");
}
