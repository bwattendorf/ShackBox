//! The modulator and demodulator together: every frame type through a
//! channel with silence, tuning offset, sample clock error and white noise.

use ardop::encode::Encoded;
use ardop::rx::{Demodulator, RxFrame};
use ardop::tx::Modulator;
use std::f64::consts::PI;

pub struct Rng(pub u64);
impl Rng {
    pub fn next_u64(&mut self) -> u64 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        self.0 >> 11
    }
    pub fn uniform(&mut self) -> f64 {
        (self.next_u64() as f64 + 0.5) / (1u64 << 53) as f64
    }
    pub fn gauss(&mut self) -> f64 {
        let (u, v) = (self.uniform(), self.uniform());
        (-2.0 * u.ln()).sqrt() * (2.0 * PI * v).cos()
    }
    pub fn bytes(&mut self, n: usize) -> Vec<u8> {
        (0..n).map(|_| self.next_u64() as u8).collect()
    }
}

/// The frame's audio, as f64.
pub fn render(e: &Encoded, leader_ms: u16) -> Vec<f64> {
    let mut m = Modulator::new();
    m.start(e.as_slice(), leader_ms).unwrap();
    let mut out = vec![];
    let mut buf = [0i16; 1000];
    loop {
        let n = m.fill(&mut buf);
        out.extend(buf[..n].iter().map(|&x| x as f64));
        if n < buf.len() {
            break;
        }
    }
    out
}

/// Shift every frequency in `x` by `hz` (analytic signal by a Hilbert FIR).
pub fn shift(x: &[f64], hz: f64) -> Vec<f64> {
    if hz == 0.0 {
        return x.to_vec();
    }
    const N: usize = 255;
    let mid = (N / 2) as isize;
    let h: Vec<f64> = (0..N)
        .map(|i| {
            let m = i as isize - mid;
            if m % 2 == 0 {
                0.0
            } else {
                let w = 0.54 - 0.46 * (2.0 * PI * i as f64 / (N - 1) as f64).cos();
                2.0 / (PI * m as f64) * w
            }
        })
        .collect();
    let n = x.len();
    let mut y = vec![0.0; n];
    for t in 0..n {
        let mut q = 0.0;
        for (i, hi) in h.iter().enumerate() {
            if *hi == 0.0 {
                continue;
            }
            let k = t as isize + mid - i as isize;
            if k >= 0 && (k as usize) < n {
                q += hi * x[k as usize];
            }
        }
        let a = 2.0 * PI * hz * t as f64 / 12000.0;
        y[t] = x[t] * a.cos() - q * a.sin();
    }
    y
}

/// Resample by `ppm` (a transmitter clock that fast), linear interpolation.
pub fn clock(x: &[f64], ppm: f64) -> Vec<f64> {
    if ppm == 0.0 {
        return x.to_vec();
    }
    let r = 1.0 + ppm * 1e-6;
    let n = (x.len() as f64 / r) as usize;
    (0..n)
        .map(|i| {
            let p = i as f64 * r;
            let k = p as usize;
            let f = p - k as f64;
            let a = x[k.min(x.len() - 1)];
            let b = x[(k + 1).min(x.len() - 1)];
            a + (b - a) * f
        })
        .collect()
}

/// Mean power of the non-silent part.
pub fn power(x: &[f64]) -> f64 {
    x.iter().map(|v| v * v).sum::<f64>() / x.len() as f64
}

/// Channel: `pre` samples of silence, the frame, `post` of silence, all with
/// white noise at `snr_db` measured in 3 kHz (None: no noise), to i16.
pub fn channel(
    sig: &[f64],
    pre: usize,
    post: usize,
    snr_db: Option<f64>,
    rng: &mut Rng,
) -> Vec<i16> {
    let p = power(sig);
    // white noise over 6 kHz; 3 kHz holds half of it
    let sigma = match snr_db {
        Some(s) => (2.0 * p / 10f64.powf(s / 10.0)).sqrt(),
        None => 0.0,
    };
    let mut out = Vec::with_capacity(pre + sig.len() + post);
    for i in 0..pre + sig.len() + post {
        let s = if i >= pre && i < pre + sig.len() {
            sig[i - pre]
        } else {
            0.0
        };
        let v = s + sigma * rng.gauss();
        out.push(v.round().clamp(-32768.0, 32767.0) as i16);
    }
    out
}

/// Run audio through a demodulator listening for `sessions`; all frames.
pub fn receive(audio: &[i16], sessions: &[u8]) -> Vec<RxFrame> {
    let mut d = Box::new(Demodulator::new());
    d.set_sessions(sessions);
    let mut got = vec![];
    for ch in audio.chunks(480) {
        d.push(ch, &mut |f| got.push(f.clone()));
    }
    got
}

// ---- frames used by the tests -------------------------------------------

const SID: u8 = 0x5A;

/// Every frame type the modem builds, with its expected payload.
fn every_frame(rng: &mut Rng) -> Vec<(Encoded, Vec<u8>)> {
    use ardop::frames::{self, Bandwidth, BandwidthSetting};
    use ardop::station::{Grid, StationId};
    let mut v = vec![];
    for t in frames::all_types().filter(|&t| frames::is_supported(t)) {
        let mut e = Encoded::new();
        if frames::is_data(t) {
            let cap = frames::info(t).unwrap().capacity();
            let short = rng.next_u64() as usize % 3;
            let data = rng.bytes(cap - short);
            e.data(t, SID, &data).unwrap();
            v.push((e, data));
        } else if frames::is_short_control(t) {
            e.control(t, SID).unwrap();
            v.push((e, vec![]));
        }
    }
    let a = StationId::parse(b"W1BAW-7").unwrap();
    let b = StationId::parse(b"N0CALL").unwrap();
    for bw in [
        Bandwidth::B200,
        Bandwidth::B500,
        Bandwidth::B1000,
        Bandwidth::B2000,
    ] {
        for forced in [false, true] {
            let mut e = Encoded::new();
            e.con_req(
                BandwidthSetting {
                    bandwidth: bw,
                    forced,
                },
                &a,
                &b,
            );
            let mut p = a.packed().to_vec();
            p.extend_from_slice(&b.packed());
            v.push((e, p));
        }
        let mut e = Encoded::new();
        e.con_ack(bw, 370, SID);
        v.push((e, vec![37]));
    }
    let mut e = Encoded::new();
    e.ping(&a, &b);
    let mut p = a.packed().to_vec();
    p.extend_from_slice(&b.packed());
    v.push((e, p));
    let mut e = Encoded::new();
    let g = Grid::parse(b"FN42ab").unwrap();
    e.id(&a, &g);
    let mut p = a.packed().to_vec();
    p.extend_from_slice(&g.packed());
    v.push((e, p));
    let mut e = Encoded::new();
    e.ping_ack(12, 80);
    let pv = e.bytes[2];
    v.push((e, vec![pv]));
    v
}

fn check(got: &[RxFrame], e: &Encoded, want: &[u8], what: &str) {
    assert_eq!(got.len(), 1, "{what}: {} frames", got.len());
    let f = &got[0];
    assert_eq!(f.frame_type, e.frame_type(), "{what}");
    assert!(f.ok, "{what}: not ok (carriers {:#x})", f.carriers_ok);
    assert_eq!(f.payload(), want, "{what}");
}

fn name(e: &Encoded) -> &'static str {
    ardop::frames::name(e.frame_type())
}

// ---- round trips -----------------------------------------------------------

#[test]
fn every_frame_type_round_trips_clean() {
    let mut rng = Rng(1);
    let frames = every_frame(&mut rng);
    assert!(frames.len() > 100);
    for (e, want) in &frames {
        let sig = render(e, 240);
        let pre = 500 + rng.next_u64() as usize % 3000;
        let audio = channel(&sig, pre, 3000, None, &mut rng);
        let got = receive(&audio, &[SID]);
        check(&got, e, want, name(e));
        assert!(
            got[0].quality >= 90,
            "{}: quality {}",
            name(e),
            got[0].quality
        );
        assert_eq!(
            got[0].session,
            if e.bytes[0] ^ e.bytes[1] == 0xFF {
                0xFF
            } else {
                SID
            }
        );
    }
}

#[test]
fn frames_for_another_session_are_not_taken() {
    let mut rng = Rng(2);
    let mut e = Encoded::new();
    e.data(0x50, 0x33, &rng.bytes(100)).unwrap();
    let audio = channel(&render(&e, 240), 1000, 2000, None, &mut rng);
    assert!(receive(&audio, &[SID]).is_empty());
    let got = receive(&audio, &[0x33]);
    assert_eq!(got.len(), 1);
    assert_eq!(got[0].session, 0x33);
}

#[test]
fn tuning_offsets_up_to_200_hz() {
    let mut rng = Rng(3);
    for t in [0x48u8, 0x4A, 0x42, 0x40, 0x46, 0x52, 0x64, 0x72, 0x74] {
        for hz in [-200.0, -123.0, -37.5, 18.0, 90.0, 200.0] {
            let mut e = Encoded::new();
            let data = rng.bytes(ardop::frames::info(t).unwrap().capacity());
            e.data(t, SID, &data).unwrap();
            let sig = shift(&render(&e, 240), hz);
            let audio = channel(&sig, 1234, 2000, None, &mut rng);
            let got = receive(&audio, &[SID]);
            check(&got, &e, &data, &format!("{} at {hz} Hz", name(&e)));
            let off = got[0].offset_dhz as f64 / 10.0;
            assert!(
                (off - hz).abs() < 2.0,
                "{} at {hz} Hz: found {off}",
                name(&e)
            );
        }
    }
}

#[test]
fn start_anywhere_and_sample_clock_off_100_ppm() {
    let mut rng = Rng(4);
    for t in [0x49u8, 0x4B, 0x41, 0x47, 0x55, 0x65, 0x75] {
        for ppm in [-100.0, 0.0, 100.0] {
            for _ in 0..3 {
                let mut e = Encoded::new();
                let data = rng.bytes(ardop::frames::info(t).unwrap().capacity());
                e.data(t, SID, &data).unwrap();
                let sig = clock(&render(&e, 240), ppm);
                let pre = rng.next_u64() as usize % 9000;
                let audio = channel(&sig, pre, 2000, None, &mut rng);
                let got = receive(&audio, &[SID]);
                check(
                    &got,
                    &e,
                    &data,
                    &format!("{} {ppm} ppm start {pre}", name(&e)),
                );
            }
        }
    }
}

#[test]
fn short_and_long_leaders() {
    let mut rng = Rng(5);
    for leader in [160u16, 200, 240, 500, 1000] {
        let mut e = Encoded::new();
        let data = rng.bytes(200);
        e.data(0x60, SID, &data).unwrap();
        let audio = channel(&render(&e, leader), 700, 1500, Some(20.0), &mut rng);
        let got = receive(&audio, &[SID]);
        check(&got, &e, &data, &format!("leader {leader}"));
        let heard = got[0].leader_ms as i32;
        assert!(
            heard >= leader as i32 - 160 && heard <= leader as i32 + 60,
            "leader {leader}: heard {heard}"
        );
    }
}

/// A scanning gateway's operator may set a leader of a second or more
/// (ardopcf's LEADER goes to 2500 ms), and every length in between must do:
/// the one just over where a fixed limit ends is the one that gets lost.
#[test]
fn leaders_over_a_second() {
    let mut rng = Rng(55);
    for leader in (1100u16..=2500).step_by(100) {
        for pre in [700usize, 1100] {
            let mut e = Encoded::new();
            let data = rng.bytes(200);
            e.data(0x60, SID, &data).unwrap();
            let audio = channel(&render(&e, leader), pre, 1500, Some(15.0), &mut rng);
            let got = receive(&audio, &[SID]);
            check(&got, &e, &data, &format!("leader {leader} after {pre}"));
            let heard = got[0].leader_ms as i32;
            assert!(
                heard >= leader as i32 - 160 && heard <= leader as i32 + 60,
                "leader {leader}: heard {heard}"
            );
        }
    }
}

#[test]
fn frames_back_to_back() {
    let mut rng = Rng(6);
    let mut audio = vec![];
    let mut want = vec![];
    for t in [0x4Cu8, 0xF0, 0x51, 0x23, 0x62, 0x10] {
        let mut e = Encoded::new();
        if ardop::frames::is_data(t) {
            let d = rng.bytes(30);
            e.data(t, SID, &d).unwrap();
            want.push((t, d));
        } else {
            e.control(t, SID).unwrap();
            want.push((t, vec![]));
        }
        audio.extend(channel(&render(&e, 240), 300, 0, Some(25.0), &mut rng));
    }
    audio.extend(vec![0i16; 2000]);
    let got = receive(&audio, &[SID]);
    let seen: Vec<(u8, Vec<u8>)> = got
        .iter()
        .map(|f| (f.frame_type, f.payload().to_vec()))
        .collect();
    assert_eq!(seen, want);
}

#[test]
fn noise_alone_decodes_nothing() {
    let mut rng = Rng(7);
    let audio: Vec<i16> = (0..12000 * 60)
        .map(|_| (3000.0 * rng.gauss()).round() as i16)
        .collect();
    let mut d = Box::new(Demodulator::new());
    d.set_sessions(&[SID]);
    let mut n = 0;
    for ch in audio.chunks(1000) {
        d.push(ch, &mut |_| n += 1);
    }
    assert_eq!(n, 0, "frames out of noise; stats {:?}", d.stats());
}

#[test]
fn moderate_noise_every_data_mode() {
    let mut rng = Rng(8);
    // 3 dB above where each mode decoded 90% in the ignored sweep below.
    for (t, snr) in [
        (0x48u8, -2.0),
        (0x4C, 0.0),
        (0x4A, -1.0),
        (0x42, -1.0),
        (0x40, -1.0),
        (0x44, 4.0),
        (0x46, 5.0),
        (0x50, 2.0),
        (0x52, 7.0),
        (0x54, 8.0),
        (0x60, 5.0),
        (0x62, 11.0),
        (0x64, 12.0),
        (0x70, 8.0),
        (0x72, 14.0),
        (0x74, 15.0),
    ] {
        let mut ok = 0;
        for _ in 0..5 {
            let mut e = Encoded::new();
            let data = rng.bytes(ardop::frames::info(t).unwrap().capacity());
            e.data(t, SID, &data).unwrap();
            let sig = shift(&render(&e, 240), 31.0);
            let audio = channel(&sig, 2000, 2000, Some(snr), &mut rng);
            let got = receive(&audio, &[SID]);
            if got.len() == 1 && got[0].ok && got[0].payload() == &data[..] {
                ok += 1;
            }
        }
        assert!(ok >= 4, "{} at {snr} dB: {ok}/5", ardop::frames::name(t));
    }
}

/// Decode rate against S/N (3 kHz) for every data mode; prints a table.
/// `cargo test -p ardop --release --test modem -- --ignored --nocapture`
#[test]
#[ignore]
fn noise_sweep() {
    let mut rng = Rng(9);
    let trials = 20;
    println!("mode                 S/N dB at which 50% / 90% of frames decode ({trials} frames a step, 30 Hz off, 240 ms leader)");
    let modes = [
        0x48u8, 0x4C, 0x4A, 0x42, 0x40, 0x44, 0x46, 0x50, 0x52, 0x54, 0x60, 0x62, 0x64, 0x70, 0x72,
        0x74,
    ];
    for t in modes {
        let mut p50 = None;
        let mut p90 = None;
        let mut snr = -12.0;
        while snr <= 36.0 {
            let mut ok = 0;
            for _ in 0..trials {
                let mut e = Encoded::new();
                let data = rng.bytes(ardop::frames::info(t).unwrap().capacity());
                e.data(t, SID, &data).unwrap();
                let sig = shift(&render(&e, 240), 30.0);
                let audio = channel(&sig, 1500, 1500, Some(snr), &mut rng);
                let got = receive(&audio, &[SID]);
                if got.len() == 1 && got[0].ok && got[0].payload() == &data[..] {
                    ok += 1;
                }
            }
            if p50.is_none() && ok * 2 >= trials {
                p50 = Some(snr);
            }
            if ok * 10 >= trials * 9 {
                p90 = Some(snr);
                break;
            }
            snr += 1.0;
        }
        println!(
            "{:20} {:>6} {:>6}",
            ardop::frames::name(t),
            fmt(p50),
            fmt(p90)
        );
    }
    // Control frames (header only) and ConReq.
    for (what, t) in [("DataACK", 0xF0u8), ("ConReq500M", 0x32)] {
        let mut p50 = None;
        let mut snr = -16.0;
        while snr <= 10.0 {
            let mut ok = 0;
            for _ in 0..trials {
                let mut e = Encoded::new();
                if t == 0x32 {
                    let a = ardop::station::StationId::parse(b"W1BAW").unwrap();
                    let b = ardop::station::StationId::parse(b"N0CALL").unwrap();
                    e.con_req(
                        ardop::frames::BandwidthSetting::from_con_req(t).unwrap(),
                        &a,
                        &b,
                    );
                } else {
                    e.control(t, SID).unwrap();
                }
                let sig = shift(&render(&e, 240), 30.0);
                let audio = channel(&sig, 1500, 1500, Some(snr), &mut rng);
                let got = receive(&audio, &[SID]);
                if got.len() == 1 && got[0].ok && got[0].frame_type == t {
                    ok += 1;
                }
            }
            if ok * 2 >= trials {
                p50 = Some(snr);
                break;
            }
            snr += 1.0;
        }
        println!("{:20} {:>6}", what, fmt(p50));
    }
}

fn fmt(v: Option<f64>) -> String {
    v.map_or("-".into(), |x| format!("{x:.0}"))
}

/// Host CPU per frame for the modulator and demodulator; prints a table.
/// `cargo test -p ardop --release --test modem timing -- --ignored --nocapture`
#[test]
#[ignore]
fn timing() {
    use std::time::Instant;
    let mut rng = Rng(10);
    println!("frame                 air s   tx ms   rx ms   rx % of real time");
    for t in [0xF0u8, 0x32, 0x48, 0x4C, 0x50, 0x60, 0x64, 0x74] {
        let mut e = Encoded::new();
        if ardop::frames::is_data(t) {
            let n = ardop::frames::info(t).unwrap().capacity();
            e.data(t, SID, &rng.bytes(n)).unwrap();
        } else if t == 0x32 {
            let a = ardop::station::StationId::parse(b"W1BAW").unwrap();
            let b = ardop::station::StationId::parse(b"N0CALL").unwrap();
            e.con_req(
                ardop::frames::BandwidthSetting::from_con_req(t).unwrap(),
                &a,
                &b,
            );
        } else {
            e.control(t, SID).unwrap();
        }
        let reps = 20;
        let t0 = Instant::now();
        let mut sig = vec![];
        for _ in 0..reps {
            sig = render(&e, 240);
        }
        let tx = t0.elapsed().as_secs_f64() / reps as f64;
        let audio = channel(&sig, 1200, 1200, Some(20.0), &mut rng);
        let t0 = Instant::now();
        for _ in 0..reps {
            assert_eq!(receive(&audio, &[SID]).len(), 1);
        }
        let rx = t0.elapsed().as_secs_f64() / reps as f64;
        let air = audio.len() as f64 / 12000.0;
        println!(
            "{:20} {:6.2} {:7.2} {:7.2} {:8.2}",
            ardop::frames::name(t),
            air,
            tx * 1e3,
            rx * 1e3,
            100.0 * rx / air
        );
    }
}
