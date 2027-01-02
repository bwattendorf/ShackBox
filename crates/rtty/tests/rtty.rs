//! RTTY: the code tables, the decoder against synthetic audio, the
//! modulator, and the two together.
use rtty::baudot::{self, Shift, FIGS, LTRS};
use rtty::decoder::Decoder;
use rtty::modulator::{Modulator, RATE};
use rtty::Baud;

struct Rng(u64);
impl Rng {
    fn gauss(&mut self) -> f32 {
        let mut s = 0.0;
        for _ in 0..12 {
            self.0 = self
                .0
                .wrapping_mul(6364136223846793005)
                .wrapping_add(1442695040888963407);
            s += (self.0 >> 40) as f32 / (1u64 << 24) as f32;
        }
        s - 6.0
    }
}

// ---- the code ---------------------------------------------------------

#[test]
fn known_code_values() {
    // The RYRY test pattern is 01010 / 10101 alternating.
    assert_eq!(baudot::encode(b'R'), Some((0b01010, Some(Shift::Letters))));
    assert_eq!(baudot::encode(b'Y'), Some((0b10101, Some(Shift::Letters))));
    for (c, code) in [
        (b'E', 0x01),
        (b'A', 0x03),
        (b'T', 0x10),
        (b'Z', 0x11),
        (b'Q', 0x17),
    ] {
        assert_eq!(
            baudot::encode(c),
            Some((code, Some(Shift::Letters))),
            "{}",
            c as char
        );
    }
    // Space, CR and LF are the same in both shifts.
    assert_eq!(baudot::encode(b' '), Some((0x04, None)));
    assert_eq!(baudot::encode(b'\r'), Some((0x08, None)));
    assert_eq!(baudot::encode(b'\n'), Some((0x02, None)));
    // Figures: the digits on the top row of the keyboard sit over QWERTYUIOP.
    for (i, c) in b"1234567890".iter().enumerate() {
        let top_row = b"QWERTYUIOP"[i];
        let (letter_code, _) = baudot::encode(top_row).unwrap();
        assert_eq!(
            baudot::encode(*c),
            Some((letter_code, Some(Shift::Figures))),
            "digit {}",
            *c as char
        );
    }
    assert_eq!((FIGS, LTRS), (0x1B, 0x1F));
}

#[test]
fn every_character_round_trips_and_no_two_share_a_code() {
    for shift in [Shift::Letters, Shift::Figures] {
        let mut seen = [false; 32];
        for code in 0..32u8 {
            let c = baudot::decode(code, shift);
            if c == 0 {
                continue;
            }
            seen[code as usize] = true;
            let (back, need) = baudot::encode(c).unwrap();
            assert_eq!(back, code, "{:?} {}", shift, c as char);
            assert!(need == Some(shift) || need.is_none());
        }
        // Everything but NUL and the two shifts prints something.
        assert_eq!(seen.iter().filter(|&&b| b).count(), 29);
    }
    // Lower case goes out as upper case; what Baudot lacks is refused.
    assert_eq!(baudot::encode(b'q'), baudot::encode(b'Q'));
    for c in [b'@', b'%', b'*', b'+', b'=', b'<', 0u8, 0x80] {
        assert_eq!(baudot::encode(c), None, "{c}");
    }
}

// ---- test signals, made without the crate's modulator ----------------

struct Sig {
    rate: u32,
    baud: Baud,
    mark: f32,
    shift: f32,
    reverse: bool,
    /// Transmitter clock error, parts per million.
    ppm: f32,
    /// Offset of both tones, Hz.
    offset: f32,
    amp: f32,
    /// Noise standard deviation per sample.
    sigma: f32,
    seed: u64,
}

impl Sig {
    fn new(rate: u32, baud: Baud) -> Self {
        Sig {
            rate,
            baud,
            mark: 2125.0,
            shift: 170.0,
            reverse: false,
            ppm: 0.0,
            offset: 0.0,
            amp: 3000.0,
            sigma: 0.0,
            seed: 1,
        }
    }

    /// A sigma that gives `snr_db` in 2500 Hz for this amplitude.
    fn with_snr(mut self, snr_db: f32) -> Self {
        let sig = self.amp * self.amp / 2.0;
        let n2500 = sig / libm::powf(10.0, snr_db / 10.0);
        self.sigma = libm::sqrtf(n2500 * (self.rate as f32 / 2.0) / 2500.0);
        self
    }

    /// Bits of the text: explicit shift before every change and after every
    /// space, so that it reads right with or without unshift-on-space.
    fn codes(text: &str) -> Vec<u8> {
        let mut out = Vec::new();
        let mut shift: Option<Shift> = None;
        for c in text.bytes() {
            let (code, need) = baudot::encode(c).unwrap();
            if let Some(n) = need {
                if shift != Some(n) {
                    out.push(if n == Shift::Letters { LTRS } else { FIGS });
                    shift = Some(n);
                }
            }
            if c == b' ' {
                shift = None;
            }
            out.push(code);
        }
        out
    }

    /// Mark (true) and space levels, as (is_mark, length in bits).
    fn levels(codes: &[u8], lead_bits: f32, tail_bits: f32) -> Vec<(bool, f32)> {
        let mut v = vec![(true, lead_bits)];
        for &c in codes {
            v.push((false, 1.0));
            for i in 0..5 {
                v.push(((c >> i) & 1 == 1, 1.0));
            }
            v.push((true, 1.5));
        }
        v.push((true, tail_bits));
        v
    }

    fn audio(&self, text: &str) -> Vec<i16> {
        // Idle on mark for 0.6 s first, longer than the decoder's settling.
        let levels = Self::levels(&Self::codes(text), 0.6 * self.baud.rate(), 10.0);
        let bit = self.rate as f32 / (self.baud.rate() * (1.0 + self.ppm * 1e-6));
        let space = if self.reverse {
            self.mark - self.shift
        } else {
            self.mark + self.shift
        };
        let mut out = Vec::new();
        let (mut phase, mut t_bits, mut idx) = (0.0f64, 0.0f32, 0usize);
        let mut left = levels[0].1;
        let mut rng = Rng(self.seed);
        while idx < levels.len() {
            let f = (if levels[idx].0 { self.mark } else { space }) + self.offset;
            phase += 2.0 * std::f64::consts::PI * f as f64 / self.rate as f64;
            let n = self.amp * phase.sin() as f32 + self.sigma * rng.gauss();
            out.push(n.clamp(-32000.0, 32000.0) as i16);
            t_bits += 1.0 / bit;
            left -= 1.0 / bit;
            if left <= 0.0 {
                idx += 1;
                if idx < levels.len() {
                    left += levels[idx].1;
                }
            }
        }
        let _ = t_bits;
        out
    }
}

fn decode(d: &mut Decoder, audio: &[i16]) -> String {
    let mut s = String::new();
    for c in audio.chunks(317) {
        d.push(c, &mut |b| s.push(b as char));
    }
    s
}

fn decoder_for(sig: &Sig) -> Decoder {
    Decoder::new(sig.rate, sig.baud, sig.mark, sig.shift, sig.reverse)
}

// ---- the decoder ------------------------------------------------------

const TEXT: &str = "CQ CQ CQ DE W1BAW W1BAW K\r\nRST 599 5NN 001 TU 73 (QRZ?)\r\n";

#[test]
fn clean_text_decodes_exactly_at_every_rate_and_speed() {
    for rate in [8000u32, 12_000, 24_000, 48_000] {
        for baud in [Baud::B45_45, Baud::B50, Baud::B75, Baud::B100] {
            let sig = Sig::new(rate, baud);
            let got = decode(&mut decoder_for(&sig), &sig.audio(TEXT));
            assert_eq!(got, TEXT, "rate {rate} {baud:?}");
        }
    }
}

#[test]
fn reversed_polarity_decodes_when_told_and_not_otherwise() {
    let mut sig = Sig::new(12_000, Baud::B45_45);
    sig.reverse = true;
    let audio = sig.audio(TEXT);
    assert_eq!(decode(&mut decoder_for(&sig), &audio), TEXT);
    // Told the wrong way round, it does not produce the text.
    let wrong = Decoder::new(12_000, Baud::B45_45, 2125.0, 170.0, false);
    let mut wrong = wrong;
    assert_ne!(decode(&mut wrong, &audio), TEXT);
}

#[test]
fn tones_a_little_off_and_a_clock_a_little_off_still_decode() {
    for offset in [-18.0f32, -9.0, 9.0, 18.0] {
        let mut sig = Sig::new(12_000, Baud::B45_45);
        sig.offset = offset;
        let got = decode(&mut decoder_for(&sig), &sig.audio(TEXT));
        assert_eq!(got, TEXT, "offset {offset} Hz");
    }
    for ppm in [-15_000.0f32, -5000.0, 5000.0, 15_000.0] {
        let mut sig = Sig::new(12_000, Baud::B45_45);
        sig.ppm = ppm;
        let got = decode(&mut decoder_for(&sig), &sig.audio(TEXT));
        assert_eq!(got, TEXT, "clock {ppm} ppm");
    }
}

#[test]
fn unshift_on_space_is_a_setting() {
    // A sender that does not repeat FIGS after the space (USOS style) is
    // only read right by a receiver that unshifts on space, and a sender
    // that does not unshift only by one that does not.
    let codes = |figs_after_space: bool| {
        let mut v = vec![
            LTRS,
            baudot::encode(b'N').unwrap().0,
            baudot::encode(b' ').unwrap().0,
            FIGS,
        ];
        v.push(baudot::encode(b'5').unwrap().0);
        v.push(baudot::encode(b' ').unwrap().0);
        if figs_after_space {
            v.push(FIGS);
        }
        v.push(baudot::encode(b'9').unwrap().0);
        v
    };
    let render = |codes: &[u8]| {
        let mut sig = Sig::new(12_000, Baud::B45_45);
        sig.amp = 3000.0;
        let levels = Sig::levels(codes, 20.0, 10.0);
        // Reuse the generator through a tiny local synth of the levels.
        let bit = 12_000.0 / sig.baud.rate();
        let mut out = Vec::new();
        let mut phase = 0.0f64;
        for (m, bits) in levels {
            let f = if m { 2125.0 } else { 2295.0 };
            for _ in 0..(bits * bit) as usize {
                phase += 2.0 * std::f64::consts::PI * f / 12_000.0;
                out.push((3000.0 * phase.sin()) as i16);
            }
        }
        out
    };
    let run = |codes: &[u8], usos: bool| {
        let mut d = Decoder::new(12_000, Baud::B45_45, 2125.0, 170.0, false);
        d.set_usos(usos);
        decode(&mut d, &render(codes))
    };
    // Figures, space, figures with no second FIGS: only a non-USOS receiver
    // reads the 9.
    assert_eq!(run(&codes(false), false), "N 5 9");
    assert_eq!(run(&codes(false), true), "N 5 O");
    // With the FIGS repeated both read it the same.
    assert_eq!(run(&codes(true), false), "N 5 9");
    assert_eq!(run(&codes(true), true), "N 5 9");
}

#[test]
fn it_prints_nothing_for_noise_and_for_silence() {
    for seed in 1..6u64 {
        let sig = Sig {
            sigma: 600.0,
            seed,
            ..Sig::new(12_000, Baud::B45_45)
        };
        let mut rng = Rng(seed);
        let noise: Vec<i16> = (0..12_000 * 60)
            .map(|_| (sig.sigma * rng.gauss()) as i16)
            .collect();
        let mut d = decoder_for(&sig);
        let got = decode(&mut d, &noise);
        assert!(got.len() <= 1, "seed {seed}: {got:?}");
    }
    let mut d = Decoder::new(12_000, Baud::B45_45, 2125.0, 170.0, false);
    assert_eq!(decode(&mut d, &vec![0i16; 12_000 * 10]), "");
}

#[test]
fn noisy_text_decodes_to_a_good_degree() {
    // The error rate at a modest signal to noise ratio. Measured with the
    // sweep below; the bound leaves room for noise realisations.
    let mut total = 0;
    let mut wrong = 0;
    for seed in 1..=8u64 {
        let sig = Sig {
            seed,
            ..Sig::new(12_000, Baud::B45_45)
        }
        .with_snr(4.0);
        let got = decode(&mut decoder_for(&sig), &sig.audio(TEXT));
        total += TEXT.len();
        wrong += edit_distance(TEXT.as_bytes(), got.as_bytes());
    }
    let rate = wrong as f32 / total as f32;
    assert!(rate < 0.06, "error rate {rate} at +4 dB in 2500 Hz");
}

fn edit_distance(a: &[u8], b: &[u8]) -> usize {
    let mut prev: Vec<usize> = (0..=b.len()).collect();
    for i in 1..=a.len() {
        let mut cur = vec![i];
        for j in 1..=b.len() {
            let sub = prev[j - 1] + (a[i - 1] != b[j - 1]) as usize;
            cur.push(sub.min(prev[j] + 1).min(cur[j - 1] + 1));
        }
        prev = cur;
    }
    prev[b.len()]
}

/// `cargo test -p rtty --release --test rtty -- --ignored --nocapture noise_sweep`
#[test]
#[ignore]
fn noise_sweep() {
    for snr in [10.0f32, 6.0, 4.0, 2.0, 0.0, -2.0, -4.0] {
        let (mut total, mut wrong) = (0, 0);
        for seed in 1..=20u64 {
            let sig = Sig {
                seed,
                ..Sig::new(12_000, Baud::B45_45)
            }
            .with_snr(snr);
            let got = decode(&mut decoder_for(&sig), &sig.audio(TEXT));
            total += TEXT.len();
            wrong += edit_distance(TEXT.as_bytes(), got.as_bytes());
        }
        println!(
            "{snr:>5} dB in 2500 Hz: {:.1}% characters wrong",
            100.0 * wrong as f32 / total as f32
        );
    }
}

// ---- the modulator ----------------------------------------------------

fn run(m: &mut Modulator) -> Vec<i16> {
    std::iter::from_fn(|| m.next_sample()).collect()
}

#[test]
fn a_character_is_a_start_bit_five_data_bits_and_one_and_a_half_stop() {
    let mut m = Modulator::new();
    m.configure(Baud::B45_45, 2125, 170, false);
    // R = 01010: start (space), 0,1,0,1,0 LSB first reads 0 1 0 1 0.
    assert_eq!(m.send(b"R"), 1);
    m.start();
    m.stop();
    let f = run(&mut m);
    // LTRS first (R is a letter and the shift is unknown), then R.
    let bit = 528;
    assert_eq!(f.len(), 2 * 3960, "two characters of 7.5 bits");
    let (mark, space) = (2125 * 8192 / 1000, 2295 * 8192 / 1000);
    let level = |c: usize, half: usize| f[c * 3960 + half * 264] as i32;
    // The second character is R: start space, then 0 1 0 1 0, then mark.
    let want = [space, space, mark, space, mark, space, mark];
    let _ = want;
    let bits: Vec<i32> = (0..7).map(|i| level(1, 2 * i)).collect();
    assert_eq!(bits[0], space, "start bit");
    for (i, expect_mark) in [false, true, false, true, false].iter().enumerate() {
        assert_eq!(
            bits[i + 1],
            if *expect_mark { mark } else { space },
            "data bit {i}"
        );
    }
    assert_eq!(bits[6], mark, "stop bit");
    assert_eq!(level(1, 14), mark, "stop is 1.5 bits");
    // Within a bit the frequency does not move.
    assert!(f[3960..3960 + bit].iter().all(|&v| v as i32 == space));
    let _ = bit;
}

#[test]
fn shifts_are_sent_when_needed_and_after_a_space_in_figures() {
    let render = |text: &[u8]| {
        let mut m = Modulator::new();
        m.send(text);
        m.start();
        m.stop();
        run(&mut m).len() / 3960
    };
    // Letters only: LTRS, then each letter.
    assert_eq!(render(b"CQ"), 1 + 2);
    // Letters then figures: LTRS, "A", FIGS, "1".
    assert_eq!(render(b"A1"), 1 + 1 + 1 + 1);
    // A space in letters keeps the shift (no extra code).
    assert_eq!(render(b"A B"), 1 + 1 + 1 + 1);
    // A space after figures forgets it: "1 2" is FIGS 1 SP FIGS 2.
    assert_eq!(render(b"1 2"), 1 + 1 + 1 + 1 + 1);
    // A line end is CR LF, once, whether sent as "\n" or "\r\n".
    assert_eq!(render(b"\n"), 2);
    assert_eq!(render(b"\r\n"), 2);
    // Characters Baudot lacks are dropped.
    assert_eq!(render(b"A@B"), render(b"AB"));
}

#[test]
fn idles_on_mark_until_stopped_and_stop_waits_for_the_queue() {
    let mut m = Modulator::new();
    m.configure(Baud::B45_45, 2125, 170, false);
    assert_eq!(m.next_sample(), None, "silent before start");
    m.start();
    for _ in 0..5000 {
        assert_eq!(
            m.next_sample(),
            Some((2125 * 8192 / 1000) as i16),
            "idle is mark"
        );
    }
    m.send(b"E");
    m.stop();
    let rest = run(&mut m);
    assert_eq!(rest.len() % 3960, 0);
    assert!(
        rest.len() >= 2 * 3960,
        "the queued character was sent before stopping"
    );
    assert!(!m.busy());
    // Abort ends at once and empties the queue.
    m.send(b"HELLO");
    m.start();
    m.next_sample();
    m.abort();
    assert_eq!((m.next_sample(), m.queued()), (None, 0));
}

#[test]
fn the_queue_takes_what_fits() {
    let mut m = Modulator::new();
    let text = vec![b'E'; 1000];
    let took = m.send(&text);
    assert!(took > 100 && took < 1000, "{took}");
    assert_eq!(m.queued(), took);
}

/// FM-modulate the frequency samples as the radio would and bring them to
/// `rate`.
fn fm(f: &[i16], carrier_hz: f64, rate: u32) -> Vec<i16> {
    let step = RATE / rate;
    let mut phase = 0.0f64;
    let mut out = Vec::new();
    for (n, &q) in f.iter().enumerate() {
        phase +=
            2.0 * std::f64::consts::PI * (carrier_hz + q as f64 * 4000.0 / 32768.0) / RATE as f64;
        if (n as u32).is_multiple_of(step) {
            out.push((3000.0 * phase.sin()) as i16);
        }
    }
    out
}

#[test]
fn what_the_modulator_sends_the_decoder_reads() {
    for baud in [Baud::B45_45, Baud::B75] {
        let mut m = Modulator::new();
        m.configure(baud, 2125 - 1000, 170, false); // tones relative to a 1000 Hz carrier
        m.send(TEXT.as_bytes());
        m.start();
        m.stop();
        let mut audio = vec![0i16; 0];
        // Lead-in idle on mark so the decoder settles, as a real call would.
        let mut lead = Modulator::new();
        lead.configure(baud, 2125 - 1000, 170, false);
        lead.start();
        let idle: Vec<i16> = (0..RATE as usize)
            .map(|_| lead.next_sample().unwrap())
            .collect();
        audio.extend(fm(&idle, 1000.0, 12_000));
        let f = run(&mut m);
        audio.extend(fm(&f, 1000.0, 12_000));
        audio.extend(vec![0i16; 6000]);
        let mut d = Decoder::new(12_000, baud, 2125.0, 170.0, false);
        let got = decode(&mut d, &audio);
        assert_eq!(got, TEXT, "{baud:?}");
    }
}

#[test]
fn reversed_transmission_puts_space_below_mark() {
    let mut m = Modulator::new();
    m.configure(Baud::B45_45, 2125, 170, true);
    m.send(b"E");
    m.start();
    m.stop();
    let f = run(&mut m);
    let (mark, space) = (2125 * 8192 / 1000, (2125 - 170) * 8192 / 1000);
    let lo = f.iter().map(|&v| v as i32).min().unwrap();
    assert!((lo - space).abs() <= 1 && f.iter().any(|&v| v as i32 == mark));
}

#[test]
fn the_squelch_follows_the_signal_and_not_the_noise() {
    // Present while a signal is there, absent in noise alone: counted over
    // the samples, so it does not depend on the framing checks.
    let sig = Sig {
        seed: 3,
        ..Sig::new(12_000, Baud::B45_45)
    }
    .with_snr(10.0);
    let audio = sig.audio(TEXT);
    let mut d = decoder_for(&sig);
    let (mut on, mut n) = (0usize, 0usize);
    for (i, c) in audio.chunks(120).enumerate() {
        d.push(c, &mut |_| {});
        if i * 120 > 12_000 && (i + 1) * 120 < audio.len() - 6000 {
            n += 1;
            on += d.signal_present() as usize;
        }
    }
    assert!(on * 10 > n * 9, "present {on} of {n} while signal is up");

    let mut rng = Rng(9);
    let noise: Vec<i16> = (0..12_000 * 30)
        .map(|_| (sig.sigma * rng.gauss()) as i16)
        .collect();
    let mut d = decoder_for(&sig);
    let (mut on, mut n) = (0usize, 0usize);
    for (i, c) in noise.chunks(120).enumerate() {
        d.push(c, &mut |_| {});
        if i * 120 > 12_000 {
            n += 1;
            on += d.signal_present() as usize;
        }
    }
    assert!(on * 20 < n, "present {on} of {n} in noise alone");
}

// ---- a contest: other stations close by ---------------------------------

const CALLS: &str = "W1AW DE K1ABC K1ABC UR 599 599 MA MA DE K1ABC K CQ TEST K1ABC K1ABC CQ ";

/// Wrong characters in `CALLS` from `a` with `other`'s signal on top.
fn wrong_beside(a: &Sig, other: &Sig) -> usize {
    let y = other.audio(
        "TEST DE N0XYZ N0XYZ CQ CQ 599 001 001 QRZ N0XYZ TEST DE N0XYZ N0XYZ CQ CQ 599 001 ",
    );
    let sum: Vec<i16> = a
        .audio(CALLS)
        .iter()
        .enumerate()
        .map(|(i, v)| {
            (i32::from(*v) + i32::from(*y.get(i).unwrap_or(&0))).clamp(-32767, 32767) as i16
        })
        .collect();
    edit_distance(
        decode(&mut decoder_for(a), &sum).trim().as_bytes(),
        CALLS.trim().as_bytes(),
    )
}

#[test]
fn a_strong_station_next_door_does_not_stop_it() {
    for baud in [Baud::B45_45, Baud::B75] {
        for off in [-700.0f32, -500.0, 500.0, 700.0] {
            for db in [0.0f32, 10.0, 20.0] {
                let mut a = Sig::new(12_000, baud);
                a.amp = 800.0;
                let a = a.with_snr(15.0);
                let mut b = Sig::new(12_000, baud);
                b.mark = a.mark + off;
                b.amp = 800.0 * 10f32.powf(db / 20.0);
                b.seed = 9;
                let bad = wrong_beside(&a, &b);
                assert!(
                    bad <= 2,
                    "{baud:?}, {off} Hz away, {db} dB stronger: {bad} wrong"
                );
            }
        }
    }
}

#[test]
fn weak_text_reads_at_minus_2_db_in_2500_hz() {
    let mut bad = 0;
    for seed in 1..9 {
        let mut a = Sig::new(12_000, Baud::B45_45).with_snr(-2.0);
        a.seed = seed;
        bad += edit_distance(
            decode(&mut decoder_for(&a), &a.audio(CALLS))
                .trim()
                .as_bytes(),
            CALLS.trim().as_bytes(),
        );
    }
    assert!(
        bad * 10 <= 8 * CALLS.len(),
        "{bad} wrong of {}",
        8 * CALLS.len()
    );
}
