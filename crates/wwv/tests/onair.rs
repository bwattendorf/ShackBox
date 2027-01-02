//! WWV as it comes out of a radio, not as a clean keyed tone: the code at 18 %
//! modulation with its low level 15 dB down, the seconds' ticks at full
//! modulation, the 500/600 Hz minute tones at half, speech-like sound, fading
//! and noise. Still made here, not a recording.

use wwv::{Decode, Receiver};

#[path = "rx_common.rs"]
mod common;
use common::{symbols, Rng};

struct Air {
    noise: f64,   // rms, of full modulation
    voice: f64,   // rms
    fade_s: f64,  // a fade every so many seconds (0 none)
    fade_db: f64, // how deep
    ppm: f64,     // the sample clock's error
    skip_s: f64,  // listening starts this far into the first minute
    tick: f64,    // the seconds' tick, Hz: WWV 1000, WWVH 1200
    other: f64,   // the other station's code as well, this strong (0 none)
}

const GOOD: Air = Air {
    noise: 0.05,
    voice: 0.0,
    fade_s: 0.0,
    fade_db: 0.0,
    ppm: 0.0,
    skip_s: 0.0,
    tick: 1000.0,
    other: 0.0,
};

fn listen(air: &Air, hour0: u16, min0: u16, minutes: u16, seed: u64) -> Vec<(u16, Decode)> {
    let rate = 12_000.0f64;
    let tau = 2.0 * core::f64::consts::PI;
    let mut rng = Rng(seed * 7919 + 13);
    let mut rx = Receiver::new(12_000).unwrap();
    let mut out = Vec::new();
    let mut lp = [0.0f64; 3];
    let total = (minutes as f64 * 60.0 * rate) as u64;
    let mut buf = Vec::new();
    let frames: Vec<[u8; 60]> = (0..minutes)
        .map(|m| {
            let t = hour0 * 60 + min0 + m;
            symbols(
                26,
                359 + t / 1440,
                t / 60 % 24,
                t % 60,
                false,
                true,
                false,
                true,
                2,
            )
        })
        .collect();
    for n in (air.skip_s * rate) as u64..total {
        let t = n as f64 / rate * (1.0 + air.ppm * 1e-6);
        let (min, s) = ((t / 60.0) as usize, t % 60.0);
        if min >= frames.len() {
            break;
        }
        let (sec, f) = (s as usize, s.fract());
        let len = [0.0, 0.17, 0.47, 0.77][frames[min][sec] as usize];
        let on = f >= 0.03 && f < 0.03 + len;
        let mut v = 0.18 * if on { 1.0 } else { 0.18 } * (tau * 100.0 * t).sin();
        if f < 0.005 {
            v += (tau * air.tick * t).sin();
        }
        if air.other > 0.0 {
            // the same code 15 ms later, its path's length changing: 100 Hz
            // that beats with the first's, once in 50 s
            let (u, k) = (f - 0.015, 0.18 * air.other);
            let on = u >= 0.03 && u < 0.03 + len;
            v += k * if on { 1.0 } else { 0.18 } * (tau * 100.02 * (t - 0.015)).sin();
        }
        if (0.03..0.99).contains(&f) && sec < 45 && min % 2 == 0 {
            v += 0.5 * (tau * 600.0 * t).sin();
        }
        // speech: noise below about 400 Hz that comes and goes three times a second
        lp[0] += (rng.gauss() - lp[0]) * 0.2;
        lp[1] += (lp[0] - lp[1]) * 0.2;
        lp[2] += (lp[1] - lp[2]) * 0.002;
        v += air.voice * 5.0 * (lp[1] - lp[2]) * (0.5 + 0.5 * (tau * 3.1 * t).sin());
        if air.fade_s > 0.0 {
            let d = air.fade_db * (0.5 + 0.5 * (tau * t / air.fade_s).sin());
            v *= 10f64.powf(-d / 20.0);
        }
        v += air.noise * rng.gauss();
        buf.push((v * 6000.0).clamp(-32768.0, 32767.0) as i16);
        if buf.len() == 256 {
            rx.push(&buf, |d| out.push((min as u16, d)));
            buf.clear();
        }
    }
    out
}

/// Every decode right (the frame that just ended), and how many.
fn right(name: &str, air: &Air, hour: u16, min: u16, minutes: u16, seed: u64) -> usize {
    let got = listen(air, hour, min, minutes, seed);
    for (m, d) in &got {
        let t = hour * 60 + min + m - 1;
        assert_eq!(
            (d.tc.day_of_year, d.tc.hour as u16, d.tc.minute as u16),
            (359 + t / 1440, t / 60 % 24, t % 60),
            "{name} seed {seed}: a wrong time"
        );
        assert_eq!((d.tc.year, d.tc.dst2, d.tc.ut1_dsec), (2026, true, 2));
    }
    println!("{name} seed {seed}: {} of {}", got.len(), minutes);
    got.len()
}

#[test]
fn a_normal_signal_with_ticks_and_tones() {
    assert!(right("good", &GOOD, 20, 8, 4, 1) >= 2);
}

#[test]
fn listening_from_the_middle_of_a_minute() {
    let air = Air {
        skip_s: 37.4,
        ..GOOD
    };
    assert!(right("middle", &air, 20, 8, 4, 2) >= 2);
}

#[test]
fn speech_over_the_code() {
    for seed in 0..3 {
        let air = Air {
            voice: 0.2,
            noise: 0.1,
            ..GOOD
        };
        assert!(right("speech", &air, 11, 57, 6, seed) >= 2);
    }
}

#[test]
fn a_noisy_signal() {
    for seed in 0..3 {
        let air = Air { noise: 0.5, ..GOOD };
        assert!(right("noisy", &air, 3, 30, 6, seed) >= 2);
    }
}

#[test]
fn a_fading_signal() {
    for seed in 0..3 {
        let air = Air {
            noise: 0.1,
            voice: 0.1,
            fade_s: 23.0,
            fade_db: 20.0,
            ..GOOD
        };
        assert!(right("fading", &air, 7, 12, 8, seed) >= 2);
    }
}

/// A fade every four seconds: each second's level is not the last one's.
/// Measured 2027-01-01 over 12 starts of 10 minutes: 0 of 120 minutes read
/// with the level of four seconds alone, 48 with each second's own.
#[test]
fn a_quick_fading_signal() {
    let air = Air {
        noise: 0.3,
        voice: 0.1,
        fade_s: 4.0,
        fade_db: 12.0,
        ..GOOD
    };
    let n: usize = (0..4)
        .map(|seed| right("quick fading", &air, 9, 33, 10, seed))
        .sum();
    assert!(n >= 4);
}

#[test]
fn wwvh_alone() {
    for seed in 0..3 {
        let air = Air {
            tick: 1200.0,
            noise: 0.3,
            voice: 0.1,
            fade_s: 17.0,
            fade_db: 15.0,
            ..GOOD
        };
        assert!(right("WWVH", &air, 5, 44, 8, seed) >= 2);
    }
}

#[test]
fn wwv_and_wwvh_at_once() {
    for seed in 0..3 {
        let air = Air {
            noise: 0.2,
            other: 0.6,
            ..GOOD
        };
        assert!(right("both", &air, 17, 20, 8, seed) >= 2);
    }
}

#[test]
fn a_sample_clock_50_ppm_off() {
    let air = Air {
        ppm: 50.0,
        noise: 0.2,
        ..GOOD
    };
    assert!(right("50 ppm", &air, 7, 12, 12, 1) >= 8);
}

#[test]
fn across_midnight() {
    let air = Air { noise: 0.2, ..GOOD };
    assert!(right("midnight", &air, 23, 55, 9, 1) >= 5);
}

#[test]
fn speech_and_noise_with_no_code_give_no_time() {
    let mut rng = Rng(77);
    let mut rx = Receiver::new(12_000).unwrap();
    let (mut a, mut b, mut got) = (0.0, 0.0, 0);
    for n in 0..12_000u32 * 60 * 12 {
        a += (rng.gauss() - a) * 0.1;
        b += (a - b) * 0.1;
        let g = 0.5 + 0.5 * (n as f64 * 0.0016).sin();
        rx.push(&[(b * g * 20000.0) as i16], |_| got += 1);
    }
    assert_eq!(got, 0);
}
