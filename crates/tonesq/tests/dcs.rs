//! DCS tests on synthetic audio and bit streams. Numbers are printed with
//! `--nocapture` and recorded in docs/cloud/tone-sq.md.

mod common;

use common::{add, noise, rms, to_q15, Rng};
use tonesq::dcs::{self, aliases, all_standard, codeword, Close, Code, Dcs};
use tonesq::encode::DcsTx;
use tonesq::filter::{Biquad, BUTTER4_Q};
use tonesq::golay;

/// NRZ +-`a` at 134.4 bit/s for the given bits, low-passed at 300 Hz.
pub fn nrz(rate: u32, bits: &[bool], a: f32) -> Vec<f32> {
    let fs = rate as f32;
    let spb = fs / 134.4;
    let n = (bits.len() as f32 * spb) as usize;
    let mut lp0 = Biquad::lowpass(fs, 300.0, BUTTER4_Q[0]);
    let mut lp1 = Biquad::lowpass(fs, 300.0, BUTTER4_Q[1]);
    (0..n)
        .map(|i| {
            let b = bits
                .get((i as f32 / spb) as usize)
                .copied()
                .unwrap_or(false);
            lp1.run(lp0.run(if b { a } else { -a }))
        })
        .collect()
}

/// `words` repeats of a 23-bit codeword, bit 0 first.
pub fn word_bits(cw: u32, words: usize) -> Vec<bool> {
    (0..words * 23).map(|i| (cw >> (i % 23)) & 1 == 1).collect()
}
fn c(code: u16, inverted: bool) -> Code {
    Code { code, inverted }
}

/// Run in 10 ms pieces; the code state after each.
fn run(d: &mut Dcs, rate: u32, x: &[f32]) -> Vec<Option<Code>> {
    let q = to_q15(x);
    q.chunks((rate / 100) as usize)
        .map(|p| {
            d.push(p);
            d.code()
        })
        .collect()
}

fn encoded(rate: u32, code: Code, secs: f32) -> Vec<f32> {
    let mut e = DcsTx::new(rate, code, 4000).unwrap();
    let mut b = vec![0i16; (secs * rate as f32) as usize];
    e.fill(&mut b);
    b.iter().map(|&v| f32::from(v) / 32768.0).collect()
}

#[test]
fn published_equivalences_hold() {
    // 023 aliases to 047 (inverted), 375 and 707; 413 is 054 inverted.
    let mut out = [c(0, false); 8];
    let n = aliases(c(0o023, false), &mut out);
    let a = &out[..n];
    assert!(a.contains(&c(0o047, true)), "{a:?}");
    assert!(a.iter().any(|x| x.code == 0o375));
    assert!(a.iter().any(|x| x.code == 0o707));
    let n = aliases(c(0o054, false), &mut out);
    assert!(out[..n].contains(&c(0o413, true)));
    // An inverted code's stream is the normal one's complement.
    assert_eq!(
        codeword(c(0o023, true)),
        !codeword(c(0o023, false)) & golay::MASK
    );
}

#[test]
fn standard_codes_have_the_marker_and_are_codewords() {
    assert_eq!(tonesq::DCS_CODES.len(), 104);
    for code in all_standard() {
        let w = codeword(code);
        assert_eq!(golay::syndrome(w), 0);
        let plain = if code.inverted { !w & golay::MASK } else { w };
        assert_eq!(plain & 0x1FF, u32::from(code.code));
        assert_eq!((plain >> 9) & 7, 0b100);
    }
}

#[test]
fn golay_corrects_every_pattern_up_to_three_bits_on_every_code() {
    // 208 codewords x 2047 patterns of 1, 2 or 3 wrong bits.
    let mut pats = Vec::new();
    for i in 0..23 {
        pats.push(1u32 << i);
        for j in i + 1..23 {
            pats.push((1 << i) | (1 << j));
            for k in j + 1..23 {
                pats.push((1 << i) | (1 << j) | (1 << k));
            }
        }
    }
    assert_eq!(pats.len(), 2047);
    for code in all_standard() {
        let w = codeword(code);
        for &e in &pats {
            assert_eq!(golay::correct(w ^ e), (w, e.count_ones()));
        }
    }
}

#[test]
fn every_code_both_polarities_decodes() {
    let mut worst_target = 0usize;
    let mut worst_search = 0usize;
    for &rate in &[8000u32, 24000] {
        let mut rng = Rng::new(rate as u64);
        for code in all_standard() {
            let mut x = noise(&mut rng, 0.003, rate as usize / 5);
            x.extend(encoded(rate, code, 1.5));
            // Target mode.
            let mut d = Dcs::new(rate).unwrap();
            d.set_target(Some(code));
            let st = run(&mut d, rate, &x);
            let k = st
                .iter()
                .position(|s| *s == Some(code))
                .unwrap_or_else(|| panic!("{code:?} at {rate}"));
            assert!(st[k..].iter().all(|s| *s == Some(code)), "{code:?} dropped");
            assert!(st[..k].iter().all(|s| s.is_none()));
            worst_target = worst_target.max(k - 20);
            // Search mode: a standard code with the same stream.
            let mut d = Dcs::new(rate).unwrap();
            let st = run(&mut d, rate, &x);
            let k = st.iter().position(|s| s.is_some()).unwrap();
            let got = st[k].unwrap();
            let mut al = [c(0, false); 8];
            let n = aliases(code, &mut al);
            assert!(al[..n].contains(&got), "{code:?} read as {got:?}");
            assert!(tonesq::tables::dcs_is_standard(got.code));
            assert!(st[k..].iter().all(|s| *s == Some(got)));
            worst_search = worst_search.max(k - 20);
        }
    }
    println!(
        "slowest open: target {} ms, search {} ms",
        worst_target * 10,
        worst_search * 10
    );
    assert!(worst_target * 10 <= 450);
}

#[test]
fn search_reports_normal_polarity_when_it_can() {
    // 023 normal and 047 inverted are one stream: searching reads it as
    // 023 (normal first); asked for 047 inverted it opens too.
    let rate = 8000;
    let x = encoded(rate, c(0o047, true), 1.0);
    let mut d = Dcs::new(rate).unwrap();
    run(&mut d, rate, &x);
    assert_eq!(d.code(), Some(c(0o023, false)));
    let mut d = Dcs::new(rate).unwrap();
    d.set_target(Some(c(0o047, true)));
    run(&mut d, rate, &x);
    assert_eq!(d.code(), Some(c(0o047, true)));
    // A different code as the target never opens.
    let mut d = Dcs::new(rate).unwrap();
    d.set_target(Some(c(0o025, false)));
    assert!(run(&mut d, rate, &x).iter().all(|s| s.is_none()));
}

#[test]
fn polarity_matters() {
    // Every code whose inverted stream is not some turn of its normal one:
    // asked for normal, an inverted transmission does not open.
    let rate = 8000;
    let mut tested = 0;
    for &code in tonesq::DCS_CODES.iter().step_by(5) {
        let mut d = Dcs::new(rate).unwrap();
        d.set_target(Some(c(code, false)));
        let st = run(&mut d, rate, &encoded(rate, c(code, true), 1.0));
        let mut al = [c(0, false); 8];
        let n = aliases(c(code, true), &mut al);
        if !al[..n].contains(&c(code, false)) {
            assert!(st.iter().all(|s| s.is_none()), "{code:o}");
            tested += 1;
        }
    }
    assert!(tested > 15);
}

#[test]
fn non_standard_code_as_target() {
    let rate = 8000;
    let code = c(0o017, false);
    assert!(!tonesq::tables::dcs_is_standard(0o017));
    let x = encoded(rate, code, 1.0);
    let mut d = Dcs::new(rate).unwrap();
    d.set_target(Some(code));
    run(&mut d, rate, &x);
    assert_eq!(d.code(), Some(code));
}

/// Bit stream with `errs` wrong bits in every word, at the same places
/// in each word, so every 23 bits in a row hold exactly `errs` of them
/// (what Golay can put right is up to three in any 23).
fn with_errors(code: Code, words: usize, errs: usize, rng: &mut Rng) -> Vec<bool> {
    let mut b = word_bits(codeword(code), words);
    let mut used = Vec::new();
    while used.len() < errs {
        let p = (rng.next_u64() % 23) as usize;
        if !used.contains(&p) {
            used.push(p);
        }
    }
    for w in 0..words {
        for &p in &used {
            b[w * 23 + p] = !b[w * 23 + p];
        }
    }
    b
}

#[test]
fn bit_errors_within_golay() {
    let rate = 8000;
    let mut rng = Rng::new(9);
    for code in all_standard().step_by(13) {
        // One wrong bit in every word: opens and stays.
        let mut d = Dcs::new(rate).unwrap();
        d.set_target(Some(code));
        let st = run(
            &mut d,
            rate,
            &nrz(rate, &with_errors(code, 12, 1, &mut rng), 0.12),
        );
        let k = st
            .iter()
            .position(|s| s.is_some())
            .unwrap_or_else(|| panic!("{code:?}"));
        assert!(
            st[k..st.len() - 2].iter().all(|s| *s == Some(code)),
            "{code:?} 1 error"
        );
        // Clean start, then three wrong bits in every word: stays open.
        let mut bits = word_bits(codeword(code), 4);
        bits.extend(with_errors(code, 20, 3, &mut rng));
        let mut d = Dcs::new(rate).unwrap();
        d.set_target(Some(code));
        let st = run(&mut d, rate, &nrz(rate, &bits, 0.12));
        let k = st.iter().position(|s| s.is_some()).unwrap();
        let held = st[k..].iter().filter(|s| **s == Some(code)).count();
        assert!(
            held * 100 >= (st.len() - k) * 97,
            "{code:?} 3 errors: {held} of {}",
            st.len() - k
        );
    }
}

#[test]
fn noise_and_random_bits_never_open() {
    let rate = 8000;
    let mut rng = Rng::new(21);
    let mut d = Dcs::new(rate).unwrap();
    let mut opened = 0;
    let mut secs = 0;
    for &sd in &[0.001f32, 0.05, 0.3] {
        for _ in 0..100 {
            let x = noise(&mut rng, sd, rate as usize);
            let o = run(&mut d, rate, &x).iter().filter(|s| s.is_some()).count();
            if o > 0 {
                println!("noise sd {sd}: open {o} x 10 ms as {:?}", d.code());
            }
            opened += o;
            secs += 1;
        }
    }
    // Random NRZ data at the right bit rate (the hardest case: clean bits,
    // no code).
    let bits: Vec<bool> = (0..134 * 600).map(|_| rng.next_u64() & 1 == 1).collect();
    let x = nrz(rate, &bits, 0.1);
    secs += 600;
    opened += run(&mut d, rate, &x).iter().filter(|s| s.is_some()).count();
    println!("noise and random bits: {secs} s, open {opened} x 10 ms");
    assert_eq!(opened, 0);
    // Silence.
    let mut d = Dcs::new(rate).unwrap();
    assert!(run(&mut d, rate, &vec![0.0; 8000])
        .iter()
        .all(|s| s.is_none()));
}

#[test]
fn noise_sweep_and_dc_offset() {
    // SNR = code power / noise power over the whole band at 8 kHz; a DC
    // offset of two to three times the code's level (a tuning error on the
    // discriminator) added throughout.
    let rate = 8000;
    let mut rng = Rng::new(4);
    println!("SNR dB (0-4 kHz)  opened  held%  wrong");
    let mut res = Vec::new();
    for snr in [10i32, 0, -6, -10, -12, -14] {
        let (mut opened, mut held, mut total, mut wrong) = (0, 0, 0, 0);
        let trials = 12;
        for (i, code) in all_standard().step_by(17).take(trials).enumerate() {
            let mut x = encoded(rate, code, 3.0);
            let p = rms(&x);
            let sd = p / 10f32.powf(snr as f32 / 20.0);
            let n = x.len();
            add(&mut x, &noise(&mut rng, sd, n));
            let dc = rng.range(2.0, 3.0) * if i % 2 == 0 { p } else { -p };
            for v in x.iter_mut() {
                *v += dc;
            }
            let mut d = Dcs::new(rate).unwrap();
            d.set_target(Some(code));
            let st = run(&mut d, rate, &x);
            wrong += st
                .iter()
                .filter(|s| s.is_some() && **s != Some(code))
                .count();
            if let Some(k) = st.iter().position(|s| s.is_some()) {
                opened += 1;
                held += st[k..].iter().filter(|s| s.is_some()).count();
                total += st.len() - k;
            }
        }
        let pct = (100 * held).checked_div(total).unwrap_or(0);
        println!("{snr:>5}  {opened:>3}/{trials}  {pct:>3}  {wrong}");
        res.push((snr, opened, pct, wrong));
    }
    for &(snr, opened, pct, wrong) in &res {
        assert_eq!(wrong, 0);
        if snr >= 0 {
            assert_eq!(opened, 12, "SNR {snr}");
            assert!(pct >= 99, "SNR {snr}");
        }
    }
}

#[test]
fn turn_off_code_closes_at_once_and_hang_otherwise() {
    let rate = 8000;
    for code in all_standard().step_by(29) {
        let mut e = DcsTx::new(rate, code, 4000).unwrap();
        let mut b = vec![0i16; 8000];
        e.fill(&mut b);
        e.turn_off();
        let mut t = vec![0i16; (dcs::TURN_OFF_MS * 8) as usize];
        e.fill(&mut t);
        b.extend(t);
        b.extend(vec![0i16; 4000]);
        let mut d = Dcs::new(rate).unwrap();
        d.set_target(Some(code));
        let x: Vec<f32> = b.iter().map(|&v| f32::from(v) / 32768.0).collect();
        let st = run(&mut d, rate, &x);
        let k = st.iter().position(|s| s.is_some()).unwrap();
        let closed = k + st[k..].iter().position(|s| s.is_none()).unwrap();
        println!("{code:?}: turn-off closed it {} ms in", (closed - 100) * 10);
        assert!(closed >= 100 && closed - 100 <= 150);
        assert_eq!(d.last_close(), Some(Close::TurnOff));
        assert!(st[closed..].iter().all(|s| s.is_none()));
    }
    // Without the turn-off: closes on the hang.
    let code = c(0o754, false);
    let mut x = encoded(rate, code, 1.0);
    x.extend(vec![0.0; 8000]);
    let mut d = Dcs::new(rate).unwrap();
    d.set_target(Some(code));
    let st = run(&mut d, rate, &x);
    let k = st.iter().position(|s| s.is_some()).unwrap();
    let closed = k + st[k..].iter().position(|s| s.is_none()).unwrap();
    println!(
        "no turn-off: closed {} ms after the stream stopped",
        (closed - 100) * 10
    );
    assert!((125..=145).contains(&closed), "{closed}");
    assert_eq!(d.last_close(), Some(Close::Hang));
    // The data does not look like a turn-off code.
    assert!(st[k..100].iter().all(|s| s.is_some()));
}

#[test]
fn refuses_bad_rates_and_keeps_target_on_reset() {
    assert!(Dcs::new(4000).is_none());
    assert!(DcsTx::new(100_000, c(0o023, false), 1).is_none());
    let rate = 16000;
    let mut d = Dcs::new(rate).unwrap();
    d.set_target(Some(c(0o023, false)));
    run(&mut d, rate, &encoded(rate, c(0o023, false), 1.0));
    assert!(d.code().is_some());
    d.reset();
    assert!(d.code().is_none());
    run(&mut d, rate, &encoded(rate, c(0o025, false), 1.0));
    assert!(d.code().is_none(), "target lost on reset");
}
