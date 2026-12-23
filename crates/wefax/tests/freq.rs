//! WEFAX: the encoder's frequency output (Open705's transmitter frequency,
//! Q15 of 4000 Hz at 24 kHz) against its audio. The frequency samples,
//! FM-modulated as the radio would and read back by our receiver, give the
//! same chart as the audio does. Encoder and receiver are both ours.
mod common;
use common::*;
use wefax::{Decoder, Encoder, TxConfig};

/// The rate of Open705's transmitter frequency samples.
const FREQ_RATE: u32 = 24_000;

fn freq(cfg: TxConfig) -> Vec<i16> {
    let mut cfg = cfg;
    cfg.rate = f64::from(FREQ_RATE);
    let mut e = Encoder::new();
    assert!(e.start(cfg));
    let mut c = Chart {
        w: cfg.width(),
        h: cfg.lines as usize,
    };
    std::iter::from_fn(|| e.next_freq_q15(&mut c)).collect()
}

fn hz(q: i16) -> f64 {
    q as f64 * 4000.0 / 32768.0
}

/// FM the frequency samples (24 kHz) to 12 kHz audio at the encoder's level.
fn synthesise(f: &[i16]) -> Vec<i16> {
    let mut phase = 0.0f64;
    let mut a = Vec::with_capacity(f.len() / 2);
    for (n, &q) in f.iter().enumerate() {
        phase += std::f64::consts::TAU * hz(q) / 24_000.0;
        if n % 2 == 0 {
            a.push((16_000.0 * phase.sin()) as i16);
        }
    }
    a
}

fn rx(cfg: &TxConfig) -> Decoder {
    let mut d = Decoder::new();
    assert!(d.set_lpm(cfg.lpm));
    d
}

/// Mean absolute difference per pixel between two decodes, line by line.
fn diff(a: &Got, b: &Got) -> f64 {
    let (mut s, mut n) = (0.0, 0usize);
    for ((ya, la), (yb, lb)) in a.lines.iter().zip(&b.lines) {
        assert_eq!(ya, yb);
        for (p, q) in la.iter().zip(lb) {
            s += (f64::from(*p) - f64::from(*q)).abs();
            n += 1;
        }
    }
    s / n.max(1) as f64
}

#[test]
fn frequency_and_audio_give_the_same_chart() {
    for (ioc, lpm, lines) in [
        (576, 120, 200),
        (288, 120, 150),
        (576, 60, 60),
        (576, 240, 200),
    ] {
        let cfg = TxConfig::new(ioc, lpm, lines);
        let w = cfg.width();
        let by_audio = decode_with(&mut rx(&cfg), &encode(cfg));
        let by_freq = decode_with(&mut rx(&cfg), &synthesise(&freq(cfg)));
        assert_eq!(by_freq.starts, vec![ioc], "{ioc}/{lpm}");
        assert_eq!(by_freq.lines.len() as u32, lines, "{ioc}/{lpm}");
        assert_eq!(by_audio.lines.len(), by_freq.lines.len(), "{ioc}/{lpm}");
        assert_eq!((by_freq.ends, by_freq.lost), (1, 0), "{ioc}/{lpm}");
        let d = diff(&by_audio, &by_freq);
        assert!(d < 1.5, "{ioc}/{lpm}: the charts differ by {d:.2} a pixel");
        let (ea, ef) = (
            grey_error(&by_audio, w, lines as usize),
            grey_error(&by_freq, w, lines as usize),
        );
        assert!(
            ef < 1.5 && ef < ea + 0.5,
            "{ioc}/{lpm}: error {ef:.2} (audio {ea:.2})"
        );
    }
}

#[test]
fn the_frequency_stream_has_the_audios_length_and_tones() {
    let cfg = TxConfig::new(576, 120, 20);
    let f = freq(cfg);
    let mut a = cfg;
    a.rate = f64::from(FREQ_RATE);
    let mut e = Encoder::new();
    assert!(e.start(a));
    let mut c = Chart {
        w: cfg.width(),
        h: 20,
    };
    assert_eq!(
        f.len(),
        std::iter::from_fn(|| e.next_sample(&mut c)).count()
    );
    assert_eq!(f.len(), (cfg.seconds() * 24_000.0).ceil() as usize);
    // Black 1500 Hz to white 2300 Hz, nothing else.
    for &q in &f {
        let h = hz(q);
        assert!(h > 1499.9 && h < 2300.1, "{h} Hz");
    }
    // The start signal: black and white alternating at 300 Hz (IOC 576):
    // 600 changes a second.
    let start = &f[..24_000];
    let changes = start.windows(2).filter(|w| w[0] != w[1]).count();
    assert!((599..=601).contains(&changes), "{changes}");
    // The last 10 s are black.
    assert!(f[f.len() - 240_000..]
        .iter()
        .all(|&q| (hz(q) - 1500.0).abs() < 0.07));
}

#[test]
fn under_noise_and_mistuning_the_frequency_reads_as_the_audio_does() {
    let cfg = TxConfig::new(576, 120, 200);
    // Two seconds of the receiver's own noise before the signal.
    let lead = noise(24_000, 300.0, 4);
    let on_air = |x: Vec<i16>| [lead.clone(), x].concat();
    let audio = encode(cfg);
    let fm = synthesise(&freq(cfg));
    for snr in [20.0, 10.0] {
        let ga = decode(&on_air(add_noise(&audio, snr, 11)));
        let gf = decode(&on_air(add_noise(&fm, snr, 11)));
        assert_eq!(gf.starts, vec![576], "{snr} dB");
        assert_eq!(gf.lines.len(), 200, "{snr} dB");
        let (ea, ef) = (grey_error(&ga, 1810, 200), grey_error(&gf, 1810, 200));
        assert!(
            ef < ea * 1.1 + 1.0,
            "{snr} dB: error {ef:.2} (audio {ea:.2})"
        );
        if snr >= 20.0 {
            assert!(ef < 12.0, "{snr} dB: error {ef}");
            assert!(slant(&gf, 1810).abs() < 3.0, "{snr} dB: slant");
        }
    }
    // A receiver tuned 80 Hz off measures it and takes it out.
    let mut d = rx(&cfg);
    let g = decode_with(&mut d, &shift(&fm, 80.0));
    assert!(
        (f64::from(d.tuning_hz()) - 80.0).abs() <= 3.0,
        "measured {}",
        d.tuning_hz()
    );
    let e = grey_error(&g, 1810, 200);
    assert!(e < 1.5, "mistuned: error {e}");
}

#[test]
fn a_finished_encoder_gives_no_more_frequency() {
    let mut e = Encoder::new();
    let mut c = Chart { w: 1810, h: 1 };
    assert_eq!(e.next_freq_q15(&mut c), None);
    let mut cfg = TxConfig::new(576, 120, 1);
    cfg.rate = f64::from(FREQ_RATE);
    assert!(e.start(cfg));
    let n = std::iter::from_fn(|| e.next_freq_q15(&mut c)).count();
    assert!(n > 0);
    assert_eq!(e.next_freq_q15(&mut c), None);
    assert!(!e.busy());
}
