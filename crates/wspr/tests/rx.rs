//! The receiver against synthetic audio: a WSPR signal (or two) at a chosen
//! start time and frequency, in white noise, 12 kHz.
use wspr::rx::{RawSpot, Receiver, Spot, MAX_SPOTS};
use wspr::{encode, symbols, Packed};

struct Rng(u64);
impl Rng {
    fn u(&mut self) -> f64 {
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.0 = x;
        ((x >> 11) as f64 + 0.5) / (1u64 << 53) as f64
    }
    fn gauss(&mut self) -> f64 {
        let (a, b) = (self.u(), self.u());
        (-2.0 * a.ln()).sqrt() * (2.0 * std::f64::consts::PI * b).cos()
    }
}

const FS: f64 = 12_000.0;
const SLOT: usize = 120 * 12_000;
const TONE_STEP: f64 = 12_000.0 / 8192.0;

struct Sig {
    call: &'static str,
    grid: &'static str,
    dbm: i8,
    /// Frequency of the lowest tone, Hz audio.
    f0: f64,
    /// Start, seconds into the slot.
    start: f64,
    /// Signal to noise in 2500 Hz, dB.
    snr_db: f64,
}

/// Audio for the slot with these signals. Noise is fixed at 1000 rms.
fn audio(sigs: &[Sig], seed: u64) -> Vec<i16> {
    let sigma = 1000.0;
    let mut rng = Rng(seed);
    let mut x: Vec<f64> = (0..SLOT).map(|_| sigma * rng.gauss()).collect();
    for s in sigs {
        add_signal(
            &mut x,
            &symbols(s.call, s.grid, s.dbm).unwrap(),
            s.f0,
            s.start,
            s.snr_db,
        );
    }
    x.iter()
        .map(|v| v.clamp(-32767.0, 32767.0) as i16)
        .collect()
}

/// Add the symbols `sym` to noise of 1000 rms at `snr_db` in 2500 Hz.
fn add_signal(x: &mut [f64], sym: &[u8; 162], f0: f64, start: f64, snr_db: f64) {
    let sigma = 1000.0;
    // SNR = (A^2/2) / (sigma^2 * 2500/6000)
    let amp = (2.0 * sigma * sigma * 2500.0 / 6000.0 * 10f64.powf(snr_db / 10.0)).sqrt();
    let start = (start * FS) as usize;
    let mut phase = 0.0f64;
    for (i, &t) in sym.iter().enumerate() {
        let f = f0 + t as f64 * TONE_STEP;
        for n in 0..8192 {
            let k = start + i * 8192 + n;
            if k >= SLOT {
                break;
            }
            x[k] += amp * phase.sin();
            phase += 2.0 * std::f64::consts::PI * f / FS;
        }
    }
}

/// The receiver is about 1 MB: run on a thread with room for it.
fn receive(audio: Vec<i16>) -> Vec<Spot> {
    std::thread::Builder::new()
        .stack_size(16 << 20)
        .spawn(move || {
            let mut rx = Box::new(Receiver::new());
            rx.start();
            for c in audio.chunks(1000) {
                rx.push(c);
            }
            let mut out = [None; MAX_SPOTS];
            let n = rx.finish(&mut out);
            out.iter().take(n).flatten().copied().collect()
        })
        .unwrap()
        .join()
        .unwrap()
}

fn find<'a>(spots: &'a [Spot], call: &str) -> Option<&'a Spot> {
    spots.iter().find(|s| s.message.call() == call)
}

#[test]
fn a_strong_signal_is_decoded_with_its_time_and_frequency() {
    let spots = receive(audio(
        &[Sig {
            call: "W1BAW",
            grid: "FN42",
            dbm: 37,
            f0: 1497.3,
            start: 2.4,
            snr_db: -10.0,
        }],
        1,
    ));
    let s = find(&spots, "W1BAW").expect("not decoded");
    assert_eq!((s.message.grid(), s.message.dbm), ("FN42", 37));
    assert!((s.freq_hz - 1497.3).abs() < 1.0, "freq {}", s.freq_hz);
    assert!((s.dt_s - 1.4).abs() < 0.3, "dt {}", s.dt_s);
    assert!((s.snr_db + 10.0).abs() < 3.0, "snr {}", s.snr_db);
    assert_eq!(spots.len(), 1, "nothing else: {spots:?}");
}

#[test]
fn a_weak_signal_in_the_middle_of_the_band_is_decoded() {
    let spots = receive(audio(
        &[Sig {
            call: "AJ4VD",
            grid: "EL89",
            dbm: 3,
            f0: 1551.6,
            start: 1.0,
            snr_db: -24.0,
        }],
        2,
    ));
    let s = find(&spots, "AJ4VD").expect("not decoded at -24 dB");
    assert!((s.freq_hz - 1551.6).abs() < 1.0);
    assert!((s.snr_db + 24.0).abs() < 4.0, "snr {}", s.snr_db);
}

#[test]
fn several_signals_at_once_each_come_out() {
    let spots = receive(audio(
        &[
            Sig {
                call: "W1BAW",
                grid: "FN42",
                dbm: 37,
                f0: 1420.0,
                start: 1.0,
                snr_db: -15.0,
            },
            Sig {
                call: "K1ABC",
                grid: "FN31",
                dbm: 10,
                f0: 1480.0,
                start: 1.6,
                snr_db: -20.0,
            },
            Sig {
                call: "G4ABC",
                grid: "IO91",
                dbm: 23,
                f0: 1560.0,
                start: 0.4,
                snr_db: -22.0,
            },
        ],
        3,
    ));
    for (c, f) in [("W1BAW", 1420.0), ("K1ABC", 1480.0), ("G4ABC", 1560.0)] {
        let s = find(&spots, c).unwrap_or_else(|| panic!("{c} missing from {spots:?}"));
        assert!((s.freq_hz - f).abs() < 1.0, "{c} at {}", s.freq_hz);
    }
    assert_eq!(spots.len(), 3, "{spots:?}");
}

#[test]
fn bits_that_are_not_a_wspr_message_come_out_raw_only() {
    // 50 bits whose callsign number is past the last type 1 call, and a
    // real message beside them.
    let odd = Packed::from_bits(0x3_FFFF_F123_4567);
    assert!(wspr::unpack(odd).is_none());
    let mut rng = Rng(7);
    let mut x: Vec<f64> = (0..SLOT).map(|_| 1000.0 * rng.gauss()).collect();
    add_signal(&mut x, &encode(odd), 1460.0, 1.0, -18.0);
    add_signal(
        &mut x,
        &symbols("W1BAW", "FN42", 37).unwrap(),
        1540.0,
        1.0,
        -18.0,
    );
    let audio: Vec<i16> = x
        .iter()
        .map(|v| v.clamp(-32767.0, 32767.0) as i16)
        .collect();
    let (spots, raw) = std::thread::Builder::new()
        .stack_size(16 << 20)
        .spawn(move || {
            let mut rx = Box::new(Receiver::new());
            let mut run = |raw: bool| {
                rx.start();
                for c in audio.chunks(1000) {
                    rx.push(c);
                }
                if raw {
                    let mut out = [None; MAX_SPOTS];
                    // Taking every decode would also take junk (beside a
                    // strong signal, all zeros decodes): the test is the
                    // caller's.
                    let n = rx.finish_raw(|p| p == odd || wspr::unpack(p).is_some(), &mut out);
                    (
                        Vec::new(),
                        out.iter()
                            .take(n)
                            .flatten()
                            .copied()
                            .collect::<Vec<RawSpot>>(),
                    )
                } else {
                    let mut out = [None; MAX_SPOTS];
                    let n = rx.finish(&mut out);
                    (
                        out.iter().take(n).flatten().copied().collect::<Vec<Spot>>(),
                        Vec::new(),
                    )
                }
            };
            let (spots, _) = run(false);
            let (_, raw) = run(true);
            (spots, raw)
        })
        .unwrap()
        .join()
        .unwrap();
    // finish: the WSPR message only, as before.
    assert_eq!(spots.len(), 1, "{spots:?}");
    assert_eq!(spots[0].message.call(), "W1BAW");
    // finish_raw taking those bits too: both, with their bits and places.
    assert_eq!(raw.len(), 2, "{raw:?}");
    let o = raw.iter().find(|r| r.packed == odd).expect("the odd bits");
    assert!((o.freq_hz - 1460.0).abs() < 1.0, "{}", o.freq_hz);
    let w = raw.iter().find(|r| r.packed != odd).unwrap();
    assert_eq!(wspr::unpack(w.packed).unwrap().call(), "W1BAW");
    assert_eq!(w.packed, wspr::pack("W1BAW", "FN42", 37).unwrap());
}

#[test]
fn the_fifty_bits_go_in_the_order_they_are_sent() {
    let p = wspr::pack("W1BAW", "FN42", 37).unwrap();
    assert_eq!(Packed::from_bits(p.bits()), p);
    // The first bit sent is the callsign number's top bit.
    assert_eq!(p.bits() >> 49, (p.call >> 27) as u64);
    assert_eq!(p.bits() & 0x3F_FFFF, p.grid_power as u64);
    assert!(p.bits() < 1 << 50);
}

#[test]
fn noise_alone_decodes_nothing() {
    let spots = receive(audio(&[], 4));
    assert!(spots.is_empty(), "{spots:?}");
}

#[test]
fn a_signal_below_the_edge_gives_nothing_not_a_wrong_message() {
    let mut wrong = 0;
    for seed in 0..3 {
        let spots = receive(audio(
            &[Sig {
                call: "W1BAW",
                grid: "FN42",
                dbm: 37,
                f0: 1500.0,
                start: 1.0,
                snr_db: -33.0,
            }],
            10 + seed,
        ));
        wrong += spots.iter().filter(|s| s.message.call() != "W1BAW").count();
    }
    assert_eq!(wrong, 0);
}

#[test]
fn band_edges_and_the_extremes_of_the_time_window() {
    for (f0, start) in [
        (1402.0, 1.0),
        (1596.0, 1.0),
        (1500.0, 0.05),
        (1500.0, 7.6),
        (1450.0, 4.3),
    ] {
        let spots = receive(audio(
            &[Sig {
                call: "K1ABC",
                grid: "FN31",
                dbm: 10,
                f0,
                start,
                snr_db: -18.0,
            }],
            20,
        ));
        let s = find(&spots, "K1ABC").unwrap_or_else(|| panic!("f0 {f0} start {start}: {spots:?}"));
        assert!((s.freq_hz - f0 as f32).abs() < 1.0, "{f0}: {}", s.freq_hz);
        assert!(
            (s.dt_s - (start as f32 - 1.0)).abs() < 0.3,
            "{start}: {}",
            s.dt_s
        );
    }
}

/// Add `sym` with a linear frequency drift of `drift_hz` over the whole
/// transmission, centred so the mean frequency is `f0` (lowest tone). The
/// instantaneous frequency of symbol `i` is `f0 + drift_hz * (i/161 - 0.5)`
/// plus the tone offset.
fn add_signal_drift(
    x: &mut [f64],
    sym: &[u8; 162],
    f0: f64,
    start: f64,
    snr_db: f64,
    drift_hz: f64,
) {
    let sigma = 1000.0;
    let amp = (2.0 * sigma * sigma * 2500.0 / 6000.0 * 10f64.powf(snr_db / 10.0)).sqrt();
    let start = (start * FS) as usize;
    let mut phase = 0.0f64;
    for (i, &t) in sym.iter().enumerate() {
        let base = f0 + drift_hz * (i as f64 / 161.0 - 0.5);
        let f = base + t as f64 * TONE_STEP;
        for n in 0..8192 {
            let k = start + i * 8192 + n;
            if k >= SLOT {
                break;
            }
            x[k] += amp * phase.sin();
            phase += 2.0 * std::f64::consts::PI * f / FS;
        }
    }
}

fn audio_drift(s: &Sig, drift_hz: f64, seed: u64) -> Vec<i16> {
    let mut rng = Rng(seed);
    let mut x: Vec<f64> = (0..SLOT).map(|_| 1000.0 * rng.gauss()).collect();
    add_signal_drift(
        &mut x,
        &symbols(s.call, s.grid, s.dbm).unwrap(),
        s.f0,
        s.start,
        s.snr_db,
        drift_hz,
    );
    x.iter()
        .map(|v| v.clamp(-32767.0, 32767.0) as i16)
        .collect()
}

/// Decode rate against a linear frequency drift, at a workable SNR. WSPR
/// signals on HF often drift a few Hz over the two minutes (a warming
/// oscillator); the front end reads each tone at a fixed bin, so a signal
/// that walks off that bin loses energy and the decode rate falls.
/// `cargo test --release -p wspr --test rx -- --ignored --nocapture drift`
#[test]
#[ignore]
fn drift() {
    for drift_hz in [0.0, 1.0, 2.0, 3.0, 4.0, -2.0, -4.0] {
        for snr in [-24.0, -26.0] {
            let mut good = 0;
            for seed in 0..10 {
                let sig = Sig {
                    call: "W1BAW",
                    grid: "FN42",
                    dbm: 37,
                    f0: 1500.0 + seed as f64 * 3.7,
                    start: 1.0 + seed as f64 * 0.31,
                    snr_db: snr,
                };
                let spots = receive(audio_drift(&sig, drift_hz, 400 + seed));
                good += find(&spots, "W1BAW").is_some() as u32;
            }
            println!("drift {drift_hz:+.0} Hz, {snr} dB: {good} of 10");
        }
    }
}

/// `cargo test --release -p wspr --test rx -- --ignored --nocapture sensitivity`
#[test]
#[ignore]
fn sensitivity() {
    for snr in [-24.0, -26.0, -27.0, -28.0, -29.0, -30.0] {
        let mut good = 0;
        for seed in 0..10 {
            let spots = receive(audio(
                &[Sig {
                    call: "W1BAW",
                    grid: "FN42",
                    dbm: 37,
                    f0: 1500.0 + seed as f64 * 3.7,
                    start: 1.0 + seed as f64 * 0.31,
                    snr_db: snr,
                }],
                100 + seed,
            ));
            good += find(&spots, "W1BAW").is_some() as u32;
        }
        println!("{snr} dB: {good} of 10");
    }
}

#[test]
fn decodes_every_time_at_minus_26_db_wherever_the_signal_sits() {
    let mut good = 0;
    for seed in 0..6 {
        let f0 = 1410.0 + seed as f64 * 31.7;
        let spots = receive(audio(
            &[Sig {
                call: "W1BAW",
                grid: "FN42",
                dbm: 37,
                f0,
                start: 0.5 + seed as f64 * 1.3,
                snr_db: -26.0,
            }],
            200 + seed,
        ));
        good += find(&spots, "W1BAW").is_some() as u32;
    }
    assert_eq!(good, 6);
}

#[test]
fn the_snr_estimate_is_within_a_couple_of_db_and_never_reads_high() {
    // Measured: 0 to 1.2 dB low from -26 to -10 dB (timing between quarter
    // symbols costs a little signal). A noise estimate off by the factor
    // between median and mean would read about 1 dB high.
    for snr in [-26.0, -22.0, -18.0, -14.0, -10.0] {
        for seed in 0..6 {
            let spots = receive(audio(
                &[Sig {
                    call: "W1BAW",
                    grid: "FN42",
                    dbm: 37,
                    f0: 1450.0 + seed as f64 * 13.1,
                    start: 1.0 + seed as f64 * 0.37,
                    snr_db: snr,
                }],
                300 + seed,
            ));
            let s = find(&spots, "W1BAW").unwrap_or_else(|| panic!("{snr} dB seed {seed}"));
            let err = s.snr_db as f64 - snr;
            assert!(
                (-1.6..=0.5).contains(&err),
                "{snr} dB seed {seed}: estimate {} ({err:+.1})",
                s.snr_db
            );
        }
    }
}
