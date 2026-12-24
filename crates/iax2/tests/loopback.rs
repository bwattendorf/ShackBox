//! Loopback between two of our own IAX2 endpoints, PC only: a call set up
//! in memory, then 8 kHz 16-bit audio both ways through the mu-law path the
//! radio would use (linear PCM -> G.711 mu-law -> voice frame -> datagram
//! -> the other endpoint -> mu-law -> linear PCM). Nothing here opens a
//! socket or reaches any AllStarLink server; it checks that what one end
//! sends is what the other end plays, to within mu-law's own error.

use iax2::call::{Call, Config, Recv, Role, State};
use iax2::g711;

const RATE: f64 = 8000.0;
const FRAME: usize = 160; // 20 ms at 8 kHz
const FRAMES: usize = 50; // one second

/// `n` samples of a tone at `hz`, amplitude `amp`, starting at sample `from`.
fn tone(hz: f64, amp: f64, from: usize, n: usize) -> Vec<i16> {
    (from..from + n)
        .map(|i| (amp * (2.0 * std::f64::consts::PI * hz * i as f64 / RATE).sin()) as i16)
        .collect()
}

/// Signal-to-error ratio in dB of `got` against `want`.
fn snr_db(want: &[i16], got: &[i16]) -> f64 {
    let sig: f64 = want.iter().map(|&s| f64::from(s) * f64::from(s)).sum();
    let err: f64 = want
        .iter()
        .zip(got)
        .map(|(&a, &b)| {
            let d = f64::from(a) - f64::from(b);
            d * d
        })
        .sum();
    if err == 0.0 {
        return 200.0;
    }
    10.0 * (sig / err).log10()
}

/// Set up a call between `a` (caller) and `b` (answerer) over a clean
/// in-memory link; both reach Up.
fn connect(a: &mut Call, b: &mut Call) {
    let mut buf = [0u8; 1500];
    let mut media = [0u8; 512];

    a.new_call(0, b"N0CALL", b"2001").unwrap();
    for t in 0..200u32 {
        let now = t * 20;
        while let Some(n) = a.drain(now, &mut buf) {
            let dg = buf[..n].to_vec();
            if let Recv::NewCall = b.recv(&dg, now, &mut media) {
                b.accept(now).unwrap();
                b.answer(now).unwrap();
            }
        }
        while let Some(n) = b.drain(now, &mut buf) {
            let dg = buf[..n].to_vec();
            let _ = a.recv(&dg, now, &mut media);
        }
        if a.state() == State::Up && b.state() == State::Up {
            return;
        }
    }
    panic!("the call never came up");
}

/// Send `pcm` from `from` to `to` 20 ms a frame through mu-law; returns
/// the PCM `to` decoded, in the order it arrived.
fn carry(from: &mut Call, to: &mut Call, start_ms: u32, pcm: &[i16]) -> Vec<i16> {
    let mut ulaw = [0u8; FRAME];
    let mut dg = [0u8; 1500];
    let mut media = [0u8; 512];
    let mut back = [0i16; FRAME];
    let mut out = Vec::new();

    for (k, chunk) in pcm.chunks(FRAME).enumerate() {
        let now = start_ms + 20 * k as u32;
        let n = g711::encode(chunk, &mut ulaw);
        assert_eq!(n, chunk.len(), "a whole frame encoded");
        let len = from.send_voice(now, &ulaw[..n], &mut dg).unwrap();
        match to.recv(&dg[..len], now, &mut media) {
            Recv::Voice(m) => {
                assert_eq!(m, n, "the frame's bytes all arrived");
                let d = g711::decode(&media[..m], &mut back);
                out.extend_from_slice(&back[..d]);
            }
            other => panic!("frame {k}: expected voice, got {other:?}"),
        }
        // keep the reliable side of the call drained (ACKs, nothing else)
        while let Some(n) = from.drain(now, &mut dg) {
            let x = dg[..n].to_vec();
            let _ = to.recv(&x, now, &mut media);
        }
        while let Some(n) = to.drain(now, &mut dg) {
            let x = dg[..n].to_vec();
            let _ = from.recv(&x, now, &mut media);
        }
    }
    out
}

#[test]
fn tone_both_ways_through_mu_law() {
    let cfg = Config::default();
    let mut a = Call::new(Role::Caller, 11, 0, cfg);
    let mut b = Call::new(Role::Answerer, 22, 0, cfg);
    connect(&mut a, &mut b);

    let up = tone(1000.0, 12000.0, 0, FRAME * FRAMES);
    let down = tone(400.0, 6000.0, 0, FRAME * FRAMES);

    let at_b = carry(&mut a, &mut b, 5000, &up);
    let at_a = carry(&mut b, &mut a, 7000, &down);

    assert_eq!(at_b.len(), up.len(), "every sample A sent reached B");
    assert_eq!(at_a.len(), down.len(), "every sample B sent reached A");
    // mu-law is ~38 dB SNR for a loud tone; demand well above what a
    // wrong byte order, a lost frame or a linear/mu-law mix-up would give
    let s_up = snr_db(&up, &at_b);
    let s_down = snr_db(&down, &at_a);
    assert!(s_up > 30.0, "A to B: {s_up:.1} dB");
    assert!(s_down > 30.0, "B to A: {s_down:.1} dB");
    assert_eq!(a.state(), State::Up);
    assert_eq!(b.state(), State::Up);
}

#[test]
fn silence_stays_silence_and_peaks_stay_peaks() {
    let cfg = Config::default();
    let mut a = Call::new(Role::Caller, 33, 0, cfg);
    let mut b = Call::new(Role::Answerer, 44, 0, cfg);
    connect(&mut a, &mut b);

    let mut pcm = vec![0i16; FRAME];
    pcm.extend(std::iter::repeat_n(i16::MAX, FRAME));
    pcm.extend(std::iter::repeat_n(i16::MIN, FRAME));
    let got = carry(&mut a, &mut b, 3000, &pcm);

    assert!(
        got[..FRAME].iter().all(|&s| s.abs() <= 8),
        "silence decoded near zero"
    );
    assert!(
        got[FRAME..2 * FRAME].iter().all(|&s| s > 30000),
        "full scale up kept"
    );
    assert!(
        got[2 * FRAME..].iter().all(|&s| s < -30000),
        "full scale down kept"
    );
}

#[test]
fn no_voice_before_the_call_is_up() {
    let mut a = Call::new(Role::Caller, 55, 0, Config::default());
    let mut dg = [0u8; 512];
    let ulaw = [0xFFu8; FRAME];
    assert!(
        a.send_voice(0, &ulaw, &mut dg).is_err(),
        "voice refused before Up"
    );
}
