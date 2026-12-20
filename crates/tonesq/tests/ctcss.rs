//! CTCSS detector tests on synthetic audio. Numbers are printed with
//! `--nocapture` and recorded in docs/cloud/tone-sq.md.

mod common;

use common::{add, noise, rms, to_q15, Rng};
use std::f32::consts::PI;
use tonesq::ctcss::{Close, Ctcss, Params};
use tonesq::filter::Biquad;
use tonesq::CTCSS_DHZ;

/// A sine of `hz` with amplitude `a`, `n` samples, starting phase `ph`.
pub fn tone(rate: u32, hz: f32, a: f32, n: usize, ph: f32) -> Vec<f32> {
    (0..n)
        .map(|i| a * (2.0 * PI * hz * i as f32 / rate as f32 + ph).sin())
        .collect()
}

/// Speech-like audio: voiced syllables (a gliding, wavering pitch from 85
/// to 230 Hz with every harmonic to 3.5 kHz, shaped by two moving
/// formants), unvoiced noise bursts and pauses, scaled to `level` RMS.
/// Nothing at all is filtered out below 300 Hz: this is harder on a tone
/// detector than a transmitter's voice, which is high-passed there.
pub fn speech(rng: &mut Rng, rate: u32, secs: f32, level: f32) -> Vec<f32> {
    let n = (secs * rate as f32) as usize;
    let fs = rate as f32;
    let mut out = vec![0.0f32; n];
    let mut i = 0usize;
    while i < n {
        let kind = rng.uni();
        let len = (rng.range(0.12, 0.32) * fs) as usize;
        let end = (i + len).min(n);
        if kind < 0.15 {
            // pause
        } else if kind < 0.3 {
            // unvoiced: noise
            for s in out.iter_mut().take(end).skip(i) {
                *s = 0.3 * rng.gauss();
            }
        } else {
            let f0_start = rng.range(85.0, 230.0);
            let mut slope = rng.range(20.0, 200.0);
            if rng.uni() < 0.5 {
                slope = -slope;
            }
            let vib_hz = rng.range(4.0, 7.0);
            let vib = rng.range(0.005, 0.02);
            let f1 = rng.range(300.0, 850.0);
            let f2 = rng.range(900.0, 2300.0);
            let mut phase = [0.0f32; 48];
            for (j, s) in out.iter_mut().take(end).skip(i).enumerate() {
                let t = j as f32 / fs;
                let f0 = (f0_start + slope * t).clamp(70.0, 300.0)
                    * (1.0 + vib * (2.0 * PI * vib_hz * t).sin());
                let env = {
                    let a = (t / 0.03).min(1.0);
                    let d = (((end - i) as f32 / fs - t) / 0.05).min(1.0);
                    a * d
                };
                let mut v = 0.0f32;
                for (k, p) in phase.iter_mut().enumerate() {
                    let h = (k + 1) as f32 * f0;
                    if h > 3500.0 {
                        break;
                    }
                    *p += 2.0 * PI * h / fs;
                    if *p > 2.0 * PI {
                        *p -= 2.0 * PI;
                    }
                    let g1 = 1.0 / (1.0 + ((h - f1) / 150.0).powi(2));
                    let g2 = 0.6 / (1.0 + ((h - f2) / 250.0).powi(2));
                    v += (g1 + g2 + 0.05) / (k as f32 + 1.0).sqrt() * p.sin();
                }
                *s = v * env;
            }
        }
        i = end;
    }
    let r = rms(&out);
    if r > 0.0 {
        for s in out.iter_mut() {
            *s *= level / r;
        }
    }
    out
}

/// High-pass at 300 Hz, 6th-order Butterworth (a transmitter's voice
/// filter, which keeps the voice out of the tone band).
pub fn tx_voice_filter(rate: u32, x: &mut [f32]) {
    let fs = rate as f32;
    let mut f = [0.517_638_1f32, std::f32::consts::FRAC_1_SQRT_2, 1.931_851_6]
        .map(|q| Biquad::highpass(fs, 300.0, q));
    for s in x.iter_mut() {
        let mut v = *s;
        for b in f.iter_mut() {
            v = b.run(v);
        }
        *s = v;
    }
}

fn hz(i: usize) -> f32 {
    f32::from(CTCSS_DHZ[i]) / 10.0
}

/// Run `x` through a detector in 10 ms pieces; the tone state after each.
fn run(d: &mut Ctcss, rate: u32, x: &[f32]) -> Vec<Option<usize>> {
    let q = to_q15(x);
    let step = (rate / 100) as usize;
    q.chunks(step)
        .map(|c| {
            d.push(c);
            d.tone()
        })
        .collect()
}

/// First 10 ms step at or after `from` where the state is `Some(t)`.
fn first_open(states: &[Option<usize>], from: usize, t: usize) -> Option<usize> {
    states.iter().skip(from).position(|s| *s == Some(t))
}

#[test]
fn refuses_bad_rates() {
    assert!(Ctcss::new(7999).is_none());
    assert!(Ctcss::new(96001).is_none());
    assert!(Ctcss::new(8000).is_some());
    assert!(Ctcss::new(48000).is_some());
}

#[test]
fn every_tone_detected_within_250_ms_and_no_other() {
    let mut rng = Rng::new(1);
    let mut worst = 0usize;
    for &rate in &[8000u32, 12000, 16000, 24000, 48000] {
        for t in 0..CTCSS_DHZ.len() {
            let mut d = Ctcss::new(rate).unwrap();
            let n0 = rate as usize / 5; // 200 ms of noise first
            let n = rate as usize * 2;
            let mut x = noise(&mut rng, 0.01, n0 + n);
            let ph = rng.range(0.0, 2.0 * PI);
            let tn = tone(rate, hz(t), 0.1, n, ph);
            add(&mut x[n0..], &tn);
            let st = run(&mut d, rate, &x);
            assert!(
                st.iter().all(|s| s.is_none() || *s == Some(t)),
                "rate {rate} tone {}: other tone seen",
                hz(t)
            );
            let k = first_open(&st, 20, t)
                .unwrap_or_else(|| panic!("rate {rate} tone {} never opened", hz(t)));
            assert!(k * 10 < 250, "rate {rate} tone {}: {} ms", hz(t), k * 10);
            assert!(
                st[20 + k..].iter().all(|s| *s == Some(t)),
                "rate {rate} tone {} dropped",
                hz(t)
            );
            worst = worst.max(k * 10);
        }
    }
    println!("slowest detection over 50 tones x 5 rates: {worst} ms");
}

#[test]
fn neighbour_tones_rejected() {
    // A transmitter on each tone, the receiver asked about its neighbours:
    // only the sent tone ever shows, with the tone sent 0.5 Hz off too.
    let rate = 8000;
    for t in 0..CTCSS_DHZ.len() {
        for off in [-0.5f32, 0.0, 0.5] {
            let mut d = Ctcss::new(rate).unwrap();
            let x = tone(rate, hz(t) + off, 0.1, rate as usize, 0.3);
            let st = run(&mut d, rate, &x);
            assert!(
                st.iter().all(|s| s.is_none() || *s == Some(t)),
                "tone {} off {off}",
                hz(t)
            );
            assert_eq!(
                st.last().copied().flatten(),
                Some(t),
                "tone {} off {off}",
                hz(t)
            );
        }
    }
}

#[test]
fn off_list_tones_open_nothing() {
    // Half-way between neighbours (at least 1.15 Hz from both) and a few
    // well away from the list: never a tone.
    let rate = 8000;
    let mut fs: Vec<f32> = (0..CTCSS_DHZ.len() - 1)
        .map(|i| (hz(i) + hz(i + 1)) / 2.0)
        .collect();
    fs.extend([50.0, 60.0, 150.0, 260.0, 280.0]);
    for f in fs {
        let mut d = Ctcss::new(rate).unwrap();
        let st = run(&mut d, rate, &tone(rate, f, 0.1, rate as usize * 2, 0.0));
        assert!(
            st.iter().all(|s| s.is_none()),
            "{f} Hz opened {:?}",
            st.iter().flatten().next().map(|&i| hz(i))
        );
    }
}

#[test]
fn silence_and_noise_never_open() {
    let rate = 8000;
    let mut d = Ctcss::new(rate).unwrap();
    let st = run(&mut d, rate, &vec![0.0; rate as usize * 2]);
    assert!(st.iter().all(|s| s.is_none()));
    let mut rng = Rng::new(7);
    let mut opened = 0;
    let mut secs = 0;
    for &sd in &[0.001f32, 0.03, 0.3] {
        let mut d = Ctcss::new(rate).unwrap();
        for _ in 0..100 {
            let x = noise(&mut rng, sd, rate as usize);
            opened += run(&mut d, rate, &x).iter().filter(|s| s.is_some()).count();
            secs += 1;
        }
    }
    println!("noise only: {secs} s, open {opened} x 10 ms");
    assert_eq!(opened, 0);
}

#[test]
fn speech_without_tone() {
    // Speech-like audio (RMS 0.2) high-passed at 300 Hz as a transmitter
    // does, and the same audio unfiltered (all its low harmonics, worse
    // than any transmitter sends): the time open is counted and must stay
    // small. A steady pitch on a tone's frequency is a tone as far as
    // the audio goes; what the filter leaves of the voice is weak,
    // though, so a level floor (`min_amplitude` 0.03, for tones of 0.05
    // as in `tone_with_speech_holds`) stops all of it.
    for &rate in &[8000u32, 24000] {
        let mut rng = Rng::new(11);
        let (mut tx_open, mut raw_open, mut floor_open, mut steps) = (0, 0, 0, 0);
        for _ in 0..12 {
            let mut x = speech(&mut rng, rate, 10.0, 0.2);
            let n = x.len();
            add(&mut x, &noise(&mut rng, 0.003, n));
            let mut d = Ctcss::new(rate).unwrap();
            let st = run(&mut d, rate, &x);
            raw_open += st.iter().filter(|s| s.is_some()).count();
            steps += st.len();
            tx_voice_filter(rate, &mut x);
            let mut d = Ctcss::new(rate).unwrap();
            tx_open += run(&mut d, rate, &x).iter().filter(|s| s.is_some()).count();
            let mut d = Ctcss::new(rate).unwrap();
            d.set_params(Params {
                min_amplitude: 0.03,
                ..Params::default()
            });
            floor_open += run(&mut d, rate, &x).iter().filter(|s| s.is_some()).count();
        }
        println!(
            "speech, no tone, {rate} Hz, 120 s: unfiltered open {raw_open}, filtered {tx_open}, filtered with level floor {floor_open}, of {steps} x 10 ms"
        );
        assert!(
            raw_open * 20 < steps,
            "unfiltered speech open {raw_open} of {steps}"
        );
        assert!(
            tx_open * 50 < steps,
            "filtered speech open {tx_open} of {steps}"
        );
        assert_eq!(floor_open, 0);
    }
}

#[test]
fn tone_in_noise_sweep() {
    // SNR = tone power / noise power over the whole band at 8 kHz.
    let rate = 8000u32;
    let mut rng = Rng::new(3);
    println!("SNR dB (0-4 kHz)  found<=250ms  found<=1s  wrong");
    let mut at = std::collections::BTreeMap::new();
    for snr in [0i32, -6, -10, -12, -14, -16, -18] {
        let (mut fast, mut slow, mut wrong) = (0, 0, 0);
        let trials = 40;
        for k in 0..trials {
            let t = (k * 7 + 3) % CTCSS_DHZ.len();
            let a = 0.05f32;
            let sd = a / 2f32.sqrt() / 10f32.powf(snr as f32 / 20.0);
            let n = rate as usize * 3 / 2;
            let n0 = rate as usize / 5;
            let mut x = noise(&mut rng, sd, n0 + n);
            add(
                &mut x[n0..],
                &tone(rate, hz(t), a, n, rng.range(0.0, 2.0 * PI)),
            );
            let mut d = Ctcss::new(rate).unwrap();
            let st = run(&mut d, rate, &x);
            if st.iter().any(|s| s.is_some() && *s != Some(t)) {
                wrong += 1;
            }
            match first_open(&st, 20, t) {
                Some(k) if k * 10 <= 250 => {
                    fast += 1;
                    slow += 1
                }
                Some(k) if k * 10 <= 1000 => slow += 1,
                _ => {}
            }
        }
        println!("{snr:>5}  {fast:>3}/{trials}  {slow:>3}/{trials}  {wrong}");
        at.insert(snr, (fast, slow, wrong));
    }
    // Every tone found in time at 0 dB, most at -6 dB, all within a
    // second there; never a wrong tone at any SNR.
    assert_eq!(at[&0].0, 40);
    assert!(at[&-6].0 >= 30, "{:?}", at[&-6]);
    assert!(at.values().all(|v| v.2 == 0));
}

#[test]
fn tone_with_speech_holds() {
    // Speech 15 dB above the tone (about a typical deviation split),
    // high-passed at 300 Hz as a transmitter does: opens within 500 ms
    // (speech in the band slows it past the 250 ms of a tone alone), then
    // never drops, never a wrong tone.
    let rate = 8000u32;
    let mut rng = Rng::new(5);
    let mut worst = 0;
    for t in [0usize, 12, 25, 33, 49] {
        let mut x = speech(&mut rng, rate, 10.0, 0.3);
        tx_voice_filter(rate, &mut x);
        let a = rms(&x) * 2f32.sqrt() / 10f32.powf(15.0 / 20.0);
        let n = x.len();
        add(&mut x, &tone(rate, hz(t), a, n, 0.0));
        for floor in [0.0f32, 0.6 * a] {
            let mut d = Ctcss::new(rate).unwrap();
            d.set_params(Params {
                min_amplitude: floor,
                ..Params::default()
            });
            let st = run(&mut d, rate, &x);
            let k = first_open(&st, 0, t).unwrap();
            worst = worst.max(k * 10);
            assert!(k * 10 <= 500, "tone {}: {} ms", hz(t), k * 10);
            let drop = st[k..].iter().position(|s| *s != Some(t));
            assert!(
                drop.is_none(),
                "tone {} dropped under speech at {:?} x 10 ms, floor {floor}: {:?}",
                hz(t),
                drop.map(|p| p + k),
                d.last_close()
            );
        }
    }
    // Unfiltered speech 10 dB above the tone (worse than any
    // transmitter): the time open is reported; never a wrong tone.
    let (mut open, mut total, mut wrong) = (0, 0, 0);
    for t in [0usize, 12, 18, 25, 49] {
        let mut x = speech(&mut rng, rate, 10.0, 0.2);
        let a = rms(&x) * 2f32.sqrt() / 10f32.powf(0.5);
        let n = x.len();
        add(&mut x, &tone(rate, hz(t), a, n, 0.0));
        let mut d = Ctcss::new(rate).unwrap();
        let st = run(&mut d, rate, &x);
        open += st.iter().skip(30).filter(|s| **s == Some(t)).count();
        wrong += st.iter().filter(|s| s.is_some() && **s != Some(t)).count();
        total += st.len() - 30;
    }
    println!("filtered speech 15 dB over the tone: slowest open {worst} ms; unfiltered 10 dB over: open {open} of {total} x 10 ms, wrong {wrong}");
    assert_eq!(wrong, 0);
}

#[test]
fn hang_bridges_short_dropouts_only() {
    let rate = 8000u32;
    let t = 20;
    let mk = |gap_ms: usize| {
        let n = rate as usize;
        let mut x = tone(rate, hz(t), 0.1, n, 0.0);
        x.extend(vec![0.0; gap_ms * rate as usize / 1000]);
        let ph = 2.0 * PI * hz(t) * x.len() as f32 / rate as f32;
        x.extend(tone(rate, hz(t), 0.1, n, ph));
        x
    };
    let mut d = Ctcss::new(rate).unwrap();
    let st = run(&mut d, rate, &mk(150));
    let k = first_open(&st, 0, t).unwrap();
    assert!(
        st[k..].iter().all(|s| *s == Some(t)),
        "150 ms gap closed it"
    );

    let mut d = Ctcss::new(rate).unwrap();
    let st = run(&mut d, rate, &mk(600));
    let k = first_open(&st, 0, t).unwrap();
    let closed = st[k..].iter().position(|s| s.is_none()).unwrap();
    assert!(st[k + closed..].contains(&Some(t)), "never reopened");
    assert_eq!(d.last_close(), Some(Close::Hang));
    // Closed between the hang (250 ms) and hang + window after the gap began.
    let gap_start = 100 - k;
    let after = closed as i64 - gap_start as i64;
    println!(
        "600 ms gap: closed {} ms after the tone stopped",
        after * 10
    );
    assert!((25..=45).contains(&after), "{after}");

    // A shorter hang, set by the caller.
    let mut d = Ctcss::new(rate).unwrap();
    d.set_hang_ms(0);
    let st = run(&mut d, rate, &mk(150));
    let k = first_open(&st, 0, t).unwrap();
    assert!(st[k..].iter().any(|s| s.is_none()), "hang 0 bridged 150 ms");
}

#[test]
fn reverse_burst_closes_at_once() {
    let rate = 8000u32;
    for t in [0usize, 24, 49] {
        let n = rate as usize;
        let mut x = tone(rate, hz(t), 0.1, n, 0.0);
        let ph = 2.0 * PI * hz(t) * n as f32 / rate as f32 + PI;
        x.extend(tone(rate, hz(t), 0.1, rate as usize * 18 / 100, ph));
        x.extend(vec![0.0; rate as usize / 2]);
        let mut d = Ctcss::new(rate).unwrap();
        let st = run(&mut d, rate, &x);
        let k = first_open(&st, 0, t).unwrap();
        let closed = k + st[k..].iter().position(|s| s.is_none()).unwrap();
        println!(
            "tone {}: closed {} ms after the reversal",
            hz(t),
            (closed - 100) * 10
        );
        assert!(closed - 100 <= 100, "{} ms", (closed - 100) * 10);
        assert!(
            st[closed..].iter().all(|s| s.is_none()),
            "reopened on the burst"
        );
        assert_eq!(d.last_close(), Some(Close::ReverseBurst));
    }
}

#[test]
fn encoder_tone_is_exact_and_detected() {
    use tonesq::encode::CtcssTx;
    assert!(
        CtcssTx::new(8000, 1500, 1000).is_none(),
        "150.0 is not in the list"
    );
    for &rate in &[8000u32, 24000] {
        for (t, &dhz) in CTCSS_DHZ.iter().enumerate() {
            let mut e = CtcssTx::new(rate, dhz, 3000).unwrap();
            let mut buf = vec![0i16; rate as usize];
            e.fill(&mut buf);
            // Zero crossings over one second give the frequency.
            let ups = buf.windows(2).filter(|w| w[0] < 0 && w[1] >= 0).count() as f32;
            assert!((ups - hz(t)).abs() <= 1.0, "{} Hz made {ups}", hz(t));
            let mut d = Ctcss::new(rate).unwrap();
            d.push(&buf);
            assert_eq!(d.tone(), Some(t));
            // The reverse burst from the encoder closes it.
            e.reverse();
            let mut b2 = vec![0i16; rate as usize * 18 / 100];
            e.fill(&mut b2);
            d.push(&b2);
            assert_eq!(d.tone(), None, "rate {rate} tone {}", hz(t));
        }
    }
}

#[test]
fn reset_forgets() {
    let rate = 8000u32;
    let mut d = Ctcss::new(rate).unwrap();
    d.set_hang_ms(1000);
    run(&mut d, rate, &tone(rate, 100.0, 0.1, 4000, 0.0));
    assert_eq!(d.tone(), Some(12));
    d.reset();
    assert_eq!(d.tone(), None);
    // The hang stayed at 1000: 600 ms of silence keeps it open.
    run(&mut d, rate, &tone(rate, 100.0, 0.1, 4000, 0.0));
    let st = run(&mut d, rate, &vec![0.0; 4800]);
    assert!(st.iter().all(|s| *s == Some(12)));
}
