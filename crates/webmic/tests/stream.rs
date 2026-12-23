use webmic::{
    build_packet, parse, Config, EndWhy, Refused, State, Stream, FLAG_END, LIMIT, MAX_PACKET,
    MAX_SAMPLES,
};
use webptt::{key_from_password, Gate};

const SALT: [u8; 16] = *b"0123456789abcdef";
const CH: [u8; 16] = *b"CHALLENGE-16BYTE";

fn key() -> [u8; 32] {
    key_from_password(&SALT, b"correct horse")
}

type S = Stream<3200>;

fn stream() -> S {
    let mut s = S::new(Config::DEFAULT);
    s.set_session(Some((key(), CH)));
    s
}

fn pkt(seq: u32, index: u32, samples: &[i16], flags: u8) -> Vec<u8> {
    let mut b = [0u8; MAX_PACKET];
    let n = build_packet(&key(), &CH, flags, seq, index, samples, &mut b).unwrap();
    b[..n].to_vec()
}

/// A tiny deterministic generator for the randomised relations.
struct Lcg(u64);
impl Lcg {
    fn next(&mut self) -> u32 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (self.0 >> 33) as u32
    }
    fn below(&mut self, n: u32) -> u32 {
        self.next() % n
    }
}

#[test]
fn round_trip_plays_the_samples_back_in_order() {
    let mut s = stream();
    let a: Vec<i16> = (0..800).map(|i| (i as i16) * 3 - 1200).collect();
    assert_eq!(s.push(0, true, &pkt(1, 0, &a[..400], 0)), Ok(400));
    assert_eq!(s.push(50, true, &pkt(2, 400, &a[400..], FLAG_END)), Ok(400));
    let mut out = vec![0i16; 1000];
    let (n, st) = s.pull(60, true, &mut out);
    assert_eq!(n, 800);
    assert_eq!(&out[..800], &a[..]); // levels well under the limiter: unchanged
    assert_eq!(st, State::Ended(EndWhy::PageEnded));
}

#[test]
fn nothing_plays_until_the_prefill_is_in() {
    let mut s = stream();
    let mut out = [0i16; 160];
    s.push(0, true, &pkt(1, 0, &[100; 400], 0)).unwrap();
    assert_eq!(s.pull(10, true, &mut out), (0, State::Filling));
    s.push(40, true, &pkt(2, 400, &[100; 400], 0)).unwrap();
    assert_eq!(s.pull(50, true, &mut out), (160, State::Talking));
}

#[test]
fn a_gap_longer_than_the_limit_always_ends_the_over() {
    let mut r = Lcg(7);
    for trial in 0..200 {
        let cfg = Config {
            gain_q8: 256,
            prefill_ms: 20 + r.below(200),
            gap_ms: 60 + r.below(1000),
            max_over_ms: 120_000,
        };
        let mut s = S::new(cfg);
        s.set_session(Some((key(), CH)));
        let mut now = r.next(); // any start, the clock may wrap
        let mut idx = r.next();
        let mut seq = 1;
        let mut out = [0i16; 80];
        // Some packets in real time, pulling all along.
        for _ in 0..(1 + r.below(20)) {
            let n = 80 * (1 + r.below(4) as usize);
            let _ = s.push(now, true, &pkt(seq, idx, &vec![5; n], 0));
            seq += 1;
            idx = idx.wrapping_add(n as u32);
            for _ in 0..(n / 80) {
                now = now.wrapping_add(10);
                let _ = s.pull(now, true, &mut out);
            }
        }
        let last = now;
        // Then nothing: pull at random steps until past the gap limit.
        let gap = s.config().gap_ms;
        loop {
            now = now.wrapping_add(1 + r.below(40));
            let (_, st) = s.pull(now, true, &mut out);
            if now.wrapping_sub(last) >= gap {
                assert!(
                    matches!(st, State::Ended(_)),
                    "trial {trial}: {st:?} after {} ms",
                    now.wrapping_sub(last)
                );
                break;
            }
        }
        // And it stays ended while PTT is held: a new packet is refused.
        assert_eq!(
            s.push(now, true, &pkt(seq, idx, &[1; 80], 0)),
            Err(Refused::Ended)
        );
        // Releasing PTT clears it; a new over may begin.
        assert_eq!(s.pull(now, false, &mut out).1, State::Idle);
        assert_eq!(s.push(now, true, &pkt(seq + 1, 0, &[1; 80], 0)), Ok(80));
        assert_eq!(s.state(), State::Filling);
    }
}

#[test]
fn replayed_packets_are_refused() {
    let mut s = stream();
    let p = pkt(5, 0, &[7; 160], 0);
    assert_eq!(s.push(0, true, &p), Ok(160));
    assert_eq!(s.push(1, true, &p), Err(Refused::OldSeq));
    // An older sequence number with new samples too.
    assert_eq!(
        s.push(2, true, &pkt(4, 160, &[7; 160], 0)),
        Err(Refused::OldSeq)
    );
    // Same index (a copy) with a new number: late.
    assert_eq!(
        s.push(3, true, &pkt(6, 0, &[7; 160], 0)),
        Err(Refused::Late)
    );
    assert_eq!(s.buffered(), 160);
}

#[test]
fn forged_packets_are_refused_and_end_the_over() {
    let mut r = Lcg(99);
    let good = pkt(1, 0, &[300; 400], 0);
    for _ in 0..300 {
        let mut s = stream();
        s.push(0, true, &good).unwrap();
        // Flip one bit anywhere in a following packet.
        let mut p = pkt(2, 400, &[300; 400], 0);
        let bit = r.below((p.len() * 8) as u32) as usize;
        p[bit / 8] ^= 1 << (bit % 8);
        let res = s.push(10, true, &p);
        assert!(res.is_err(), "a flipped bit {bit} was accepted");
        if res == Err(Refused::Wrong) {
            assert_eq!(s.state(), State::Ended(EndWhy::AuthFailed));
            assert_eq!(s.buffered(), 0);
        }
    }
    // Signed with another password's key, or another session's challenge.
    let other = key_from_password(&SALT, b"wrong");
    let mut b = [0u8; MAX_PACKET];
    let n = build_packet(&other, &CH, 0, 1, 0, &[1; 80], &mut b).unwrap();
    let mut s = stream();
    assert_eq!(s.push(0, true, &b[..n]), Err(Refused::Wrong));
    let n = build_packet(&key(), &[0; 16], 0, 1, 0, &[1; 80], &mut b).unwrap();
    assert_eq!(s.push(0, true, &b[..n]), Err(Refused::Wrong));
    // No session: nothing taken.
    let mut s = S::new(Config::DEFAULT);
    assert_eq!(
        s.push(0, true, &pkt(1, 0, &[1; 80], 0)),
        Err(Refused::NoSession)
    );
}

#[test]
fn the_buffer_never_grows_past_its_size() {
    let mut r = Lcg(3);
    let mut s = Stream::<1000>::new(Config::DEFAULT);
    s.set_session(Some((key(), CH)));
    let mut idx = 0u32;
    let mut out = [0i16; 200];
    for seq in 1..3000u32 {
        let n = 1 + r.below(MAX_SAMPLES as u32) as usize;
        // Sometimes skip ahead a little (a lost packet), sometimes not.
        let skip = if r.below(10) == 0 { r.below(400) } else { 0 };
        idx = idx.wrapping_add(skip);
        let before = s.buffered();
        let res = s.push(seq, true, &pkt(seq, idx, &vec![9; n], 0));
        if res.is_ok() {
            idx = idx.wrapping_add(n as u32);
        } else if res == Err(Refused::Full) {
            assert_eq!(s.buffered(), before, "a refused packet changed the buffer");
        }
        assert!(s.buffered() <= s.capacity());
        if r.below(3) == 0 {
            let _ = s.pull(seq, true, &mut out);
        }
        if !s.state().active() {
            let _ = s.pull(seq, false, &mut out); // release, start over
        }
    }
}

#[test]
fn a_lost_packet_is_filled_with_silence_a_big_jump_ends_it() {
    let mut s = stream();
    s.push(0, true, &pkt(1, 0, &[1000; 800], 0)).unwrap();
    // 160 samples missing, then more audio.
    s.push(10, true, &pkt(2, 960, &[1000; 160], 0)).unwrap();
    let mut out = [0i16; 1200];
    let (n, _) = s.pull(20, true, &mut out);
    assert_eq!(n, 1120);
    assert!(out[800..960].iter().all(|&x| x == 0));
    assert!(out[960..1120].iter().all(|&x| x == 1000));
    // A jump by more than the gap limit (300 ms = 2400 samples).
    assert_eq!(
        s.push(30, true, &pkt(3, 1120 + 2401, &[1; 80], 0)),
        Err(Refused::Ended)
    );
    assert_eq!(s.state(), State::Ended(EndWhy::Lost));
}

#[test]
fn ptt_dropped_by_the_gate_ends_the_over_at_once() {
    let key = key();
    let mut g = Gate::new(Some(key), 500, 60_000, 30_000);
    let ch = g.challenge(0, CH).unwrap();
    g.login(0, &webptt::login_response(&key, &ch)).unwrap();
    g.command(
        0,
        1,
        1,
        &webptt::command_mac(&key, &ch, 1, webptt::Op::PttOn),
    )
    .unwrap();
    let mut s = S::new(Config::DEFAULT);
    s.set_session(g.session());
    let mut b = [0u8; MAX_PACKET];
    let mut out = [0i16; 160];
    let mut idx = 0;
    let mut now = 0;
    let mut was_talking = false;
    for seq in 1..60u32 {
        let n = build_packet(&key, &ch, 0, seq, idx, &[50; 160], &mut b).unwrap();
        // The page's mic packets carry on, but its keep-alives stopped.
        let res = s.push(now, g.ptt(now), &b[..n]);
        let _ = s.pull(now, g.ptt(now), &mut out);
        if now < 500 {
            was_talking |= s.state() == State::Talking;
        } else {
            assert!(res.is_err());
            assert!(!s.state().active() || s.state() == State::Idle);
        }
        idx += 160;
        now += 20;
    }
    assert!(was_talking);
    assert!(!s.state().active());
    // A log out takes the session away: the old one's packets no longer verify.
    s.set_session(None);
    let n = build_packet(&key, &ch, 0, 100, 0, &[1; 80], &mut b).unwrap();
    assert_eq!(s.push(now, true, &b[..n]), Err(Refused::NoSession));
}

#[test]
fn the_over_ends_at_its_longest_time_even_with_audio_flowing() {
    let cfg = Config {
        max_over_ms: 5_000,
        ..Config::DEFAULT
    };
    let mut s = S::new(cfg);
    s.set_session(Some((key(), CH)));
    let mut out = [0i16; 160];
    let mut ended_at = None;
    for k in 0..400u32 {
        let now = k * 20;
        let _ = s.push(now, true, &pkt(k + 1, k * 160, &[10; 160], 0));
        let (_, st) = s.pull(now, true, &mut out);
        if st == State::Ended(EndWhy::OverLimit) {
            ended_at = Some(now);
            break;
        }
    }
    assert_eq!(ended_at, Some(5000));
    // The 2-minute ceiling cannot be raised.
    let s = S::new(Config {
        max_over_ms: 10_000_000,
        ..Config::DEFAULT
    });
    assert_eq!(s.config().max_over_ms, 120_000);
}

#[test]
fn limiter_and_level_meter() {
    let mut r = Lcg(11);
    let mut s = S::new(Config {
        gain_q8: 1024,
        ..Config::DEFAULT
    });
    s.set_session(Some((key(), CH)));
    let loud: Vec<i16> = (0..1600).map(|_| r.next() as i16).collect();
    s.push(0, true, &pkt(1, 0, &loud, FLAG_END)).unwrap();
    let (peak, clipped) = s.level();
    assert!(i32::from(peak) <= LIMIT && peak > 0 && clipped > 0);
    assert_eq!(s.level().0, 0, "the peak resets when read");
    let mut out = [0i16; 1600];
    let (n, _) = s.pull(1, true, &mut out);
    assert_eq!(n, 1600);
    assert!(out.iter().all(|&x| i32::from(x).abs() <= LIMIT));
}

#[test]
fn parse_refuses_bad_lengths_and_formats() {
    let p = pkt(1, 0, &[1; 10], 0);
    assert!(parse(&p).is_ok());
    for cut in 0..p.len() {
        assert!(parse(&p[..cut]).is_err());
    }
    let mut longer = p.clone();
    longer.push(0);
    assert_eq!(parse(&longer).err(), Some(Refused::Length));
    let mut bad = p.clone();
    bad[0] = b'X';
    assert_eq!(parse(&bad).err(), Some(Refused::Format));
    let mut b = [0u8; MAX_PACKET + 2];
    assert!(build_packet(&key(), &CH, 0, 1, 0, &[0; MAX_SAMPLES + 1], &mut b).is_none());
    assert!(build_packet(&key(), &CH, 0, 1, 0, &[], &mut b).is_none());
}

#[test]
fn shared_vector_with_the_page_script() {
    // web/test/webmic.vectors: the page script must build the same bytes.
    let p = pkt(7, 1234, &[0, 1, -1, 32767, -32768, 1000], FLAG_END);
    let hex: String = p.iter().map(|b| format!("{b:02x}")).collect();
    let file = std::fs::read_to_string(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../web/test/webmic.vectors"
    ))
    .unwrap();
    assert_eq!(file.trim(), hex);
}
