//! The FM frequency-path encoders (`freq`), round-tripped through the
//! real CTCSS and DCS detectors in the frequency domain.
//!
//! The encoders make 24 kHz Q15-of-4000-Hz frequency samples. A radio
//! FM-modulates them and the far receiver's discriminator recovers the
//! deviation as 5 units a hertz (Open705's scale). So a sample `q` of
//! value v (deviation `v / Q15_PER_HZ` Hz) is seen by the receiver as
//! `5 * v / Q15_PER_HZ = v * 20000 / 32768` discriminator units; that is
//! what is fed back to the detector here, modelling the whole path.
//!
//! Nothing keys a radio; these are samples only.

use tonesq::ctcss::{Close as CClose, Ctcss};
use tonesq::dcs::{Close as DClose, Code, Dcs};
use tonesq::freq::{
    ctcss_fm, ctcss_fm_default, dcs_fm, dcs_fm_default, DEFAULT_DEV_DHZ, LINK_RATE, MAX_DEV_DHZ,
    Q15_PER_HZ, SAMPLES_PER_MIC,
};
use tonesq::{CTCSS_DHZ, DCS_CODES};

/// Q15-of-4000-Hz frequency sample to FM discriminator (5 units a Hz),
/// as the far receiver sees it.
fn to_disc(q: &[i16]) -> Vec<i16> {
    q.iter()
        .map(|&v| {
            let d = f32::from(v) * (5.0 / Q15_PER_HZ);
            d.clamp(-32768.0, 32767.0) as i16
        })
        .collect()
}

/// Push `disc` to the detector in 10 ms pieces.
fn feed_ctcss(d: &mut Ctcss, disc: &[i16]) {
    let step = (LINK_RATE / 100) as usize;
    for c in disc.chunks(step) {
        d.push(c);
    }
}

fn feed_dcs(d: &mut Dcs, disc: &[i16]) {
    let step = (LINK_RATE / 100) as usize;
    for c in disc.chunks(step) {
        d.push(c);
    }
}

fn c(code: u16, inverted: bool) -> Code {
    Code { code, inverted }
}

#[test]
fn ctcss_fm_detects_every_tone_and_no_other() {
    // Every one of the 50 tones, made as a frequency command, must be
    // detected as itself and never as a different tone.
    for (i, &dhz) in CTCSS_DHZ.iter().enumerate() {
        let mut e = ctcss_fm_default(dhz).unwrap();
        let mut q = vec![0i16; (LINK_RATE as usize) / 2]; // 0.5 s
        e.fill(&mut q);
        let disc = to_disc(&q);
        let mut d = Ctcss::new(LINK_RATE).unwrap();
        feed_ctcss(&mut d, &disc);
        assert_eq!(
            d.tone(),
            Some(i),
            "tone {} ({}.{} Hz)",
            i,
            dhz / 10,
            dhz % 10
        );
    }
}

#[test]
fn ctcss_fm_reverse_burst_closes_at_once() {
    let dhz = 1000; // 100.0 Hz
    let mut e = ctcss_fm_default(dhz).unwrap();
    let mut q = vec![0i16; (LINK_RATE as usize) / 2];
    e.fill(&mut q);
    let mut d = Ctcss::new(LINK_RATE).unwrap();
    feed_ctcss(&mut d, &to_disc(&q));
    assert!(d.tone().is_some(), "did not open");

    e.reverse();
    let mut burst = vec![0i16; (LINK_RATE as usize) * 180 / 1000]; // 180 ms
    e.fill(&mut burst);
    feed_ctcss(&mut d, &to_disc(&burst));
    assert_eq!(d.tone(), None, "reverse burst did not close");
    assert_eq!(d.last_close(), Some(CClose::ReverseBurst));
}

#[test]
fn dcs_fm_round_trips_several_codes_both_polarities() {
    // Pinning the detector to the sent code (some codes share a bit
    // stream with an alias, so a searching detector reports the
    // normal-polarity representative): the right code opens, a different
    // code does not.
    for &code in &[0o023u16, 0o047, 0o754, 0o311] {
        for inverted in [false, true] {
            let sent = c(code, inverted);
            let mut e = dcs_fm_default(sent).unwrap();
            let mut q = vec![0i16; LINK_RATE as usize]; // 1 s
            e.fill(&mut q);
            let disc = to_disc(&q);

            let mut d = Dcs::new(LINK_RATE).unwrap();
            d.set_target(Some(sent));
            feed_dcs(&mut d, &disc);
            assert_eq!(d.code(), Some(sent), "code {code:o} inverted={inverted}");

            // A detector pinned to a different code must not open on it.
            let other = c(0o172, !inverted);
            let mut w = Dcs::new(LINK_RATE).unwrap();
            w.set_target(Some(other));
            feed_dcs(&mut w, &disc);
            assert_eq!(w.code(), None, "wrong target opened on {code:o}");
        }
    }
}

#[test]
fn dcs_fm_turn_off_closes_at_once() {
    let code = c(0o051, false);
    let mut e = dcs_fm_default(code).unwrap();
    let mut q = vec![0i16; LINK_RATE as usize];
    e.fill(&mut q);
    let mut d = Dcs::new(LINK_RATE).unwrap();
    feed_dcs(&mut d, &to_disc(&q));
    assert_eq!(d.code(), Some(code), "did not open");

    e.turn_off();
    let mut off = vec![0i16; (LINK_RATE as usize) * 200 / 1000]; // 200 ms
    e.fill(&mut off);
    feed_dcs(&mut d, &to_disc(&off));
    assert_eq!(d.code(), None, "turn-off did not close");
    assert_eq!(d.last_close(), Some(DClose::TurnOff));
}

#[test]
fn ctcss_starts_at_zero_and_is_phase_continuous_across_fills() {
    let mut whole = ctcss_fm_default(1000).unwrap();
    let mut split = ctcss_fm_default(1000).unwrap();
    let mut a = vec![0i16; 4800];
    whole.fill(&mut a);
    assert_eq!(a[0], 0, "did not start at a zero crossing");

    let mut b = vec![0i16; 4800];
    for part in b.chunks_mut(777) {
        split.fill(part);
    }
    assert_eq!(a, b, "the waveform jumps across fill boundaries");
}

#[test]
fn dcs_is_continuous_across_fills() {
    let code = c(0o023, false);
    let mut whole = dcs_fm_default(code).unwrap();
    let mut split = dcs_fm_default(code).unwrap();
    let mut a = vec![0i16; 4800];
    whole.fill(&mut a);
    let mut b = vec![0i16; 4800];
    for part in b.chunks_mut(617) {
        split.fill(part);
    }
    assert_eq!(a, b, "the code stream jumps across fill boundaries");
}

#[test]
fn ctcss_deviation_matches_the_request_and_is_sub_audible() {
    // The peak frequency sample reads back as the requested deviation.
    for dev_dhz in [5000u16, DEFAULT_DEV_DHZ, 10000] {
        let mut e = ctcss_fm(1000, dev_dhz).unwrap();
        let mut q = vec![0i16; LINK_RATE as usize]; // 1 s, many cycles
        e.fill(&mut q);
        let peak = q.iter().map(|&v| i32::from(v).abs()).max().unwrap() as f32;
        let dev_hz = peak / Q15_PER_HZ;
        let want = f32::from(dev_dhz) / 10.0;
        assert!(
            (dev_hz - want).abs() < 2.0,
            "dev {dev_hz} Hz, wanted {want}"
        );
        assert!(dev_hz <= f32::from(MAX_DEV_DHZ) / 10.0, "above the ceiling");
    }
}

#[test]
fn dcs_deviation_stays_near_the_request() {
    // DCS is a low-passed square: the peak may ring a little above the
    // set deviation but stays sub-audible and near it.
    let mut e = dcs_fm(c(0o023, false), DEFAULT_DEV_DHZ).unwrap();
    let mut q = vec![0i16; LINK_RATE as usize];
    e.fill(&mut q);
    let peak = q.iter().map(|&v| i32::from(v).abs()).max().unwrap() as f32;
    let dev_hz = peak / Q15_PER_HZ;
    let want = f32::from(DEFAULT_DEV_DHZ) / 10.0;
    assert!(dev_hz > 0.5 * want, "peak deviation {dev_hz} Hz too small");
    assert!(
        dev_hz < 1.25 * want,
        "peak deviation {dev_hz} Hz rings too high"
    );
}

#[test]
fn rate_is_three_frequency_samples_per_mic_sample() {
    assert_eq!(LINK_RATE, SAMPLES_PER_MIC * 8000);
    assert_eq!(DCS_CODES.len(), 104);
}
