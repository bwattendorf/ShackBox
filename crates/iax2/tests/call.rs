//! Two of our own endpoints calling each other over an in-memory link that
//! drops datagrams: NEW/ACCEPT/ANSWER, voice, PING/PONG, LAGRQ/LAGRP, and
//! HANGUP, with ACK and retransmission recovering every drop.

use iax2::call::{Call, Config, Recv, Role, State};

/// A link that carries datagrams from one side to the other and drops some
/// of them. The drop decision comes from a seeded xorshift generator, so
/// the run is fully reproducible but the loss is not periodic (a periodic
/// "every Nth" drop can phase-lock with the retransmit timer and starve one
/// frame forever, which is a model artifact, not how a real link behaves).
struct Link {
    /// Queues of (deliver_at_tick, bytes) for each direction.
    to_b: Vec<(u32, Vec<u8>)>,
    to_a: Vec<(u32, Vec<u8>)>,
    /// Drop when `rand % 100 < loss_pct`.
    loss_pct: u32,
    rng: u64,
    sent: u32,
    /// Datagrams dropped (for the assertion that loss really happened).
    dropped: u32,
}

impl Link {
    fn new(loss_pct: u32) -> Self {
        Link {
            to_b: Vec::new(),
            to_a: Vec::new(),
            loss_pct,
            rng: 0x1234_5678_9abc_def1,
            sent: 0,
            dropped: 0,
        }
    }

    fn drop_it(&mut self) -> bool {
        // xorshift64; reproducible.
        let mut x = self.rng;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.rng = x;
        self.sent += 1;
        if self.loss_pct != 0 && (x % 100) < self.loss_pct as u64 {
            self.dropped += 1;
            true
        } else {
            false
        }
    }

    /// Side A -> B. The datagram, if not dropped, arrives on the next tick.
    fn a_to_b(&mut self, now: u32, dg: &[u8]) {
        if !self.drop_it() {
            self.to_b.push((now, dg.to_vec()));
        }
    }
    fn b_to_a(&mut self, now: u32, dg: &[u8]) {
        if !self.drop_it() {
            self.to_a.push((now, dg.to_vec()));
        }
    }
}

fn cfg() -> Config {
    Config {
        // Retransmit quickly relative to the tick so recovery fits the run.
        retransmit_ms: 60,
        max_retries: 20,
        ..Config::default()
    }
}

#[test]
fn full_call_over_a_lossy_link() {
    const TICK: u32 = 20; // ms per tick (one 20 ms voice frame)
    let mut a = Call::new(Role::Caller, 101, 0, cfg());
    let mut b = Call::new(Role::Answerer, 202, 0, cfg());
    let mut link = Link::new(30); // drop ~30% of datagrams

    // A places the call.
    a.new_call(0, b"W1BAW", b"2001").unwrap();

    let mut b_answered_sent = false;
    let mut a_got_answered = false;
    let mut b_accepted = false;
    let mut voice_bytes_at_b = 0usize;
    let mut voice_bytes_at_a = 0usize;
    let mut lag_seen: Option<u32> = None;
    let mut hangup_requested = false;
    let mut a_hungup = false;
    let mut b_hungup = false;
    let mut a_was_up = false;
    let mut b_was_up = false;

    let mut scratch = [0u8; 1024];
    let mut media = [0u8; 512];

    for t in 0..2000u32 {
        let now = t * TICK;

        // --- deliver anything queued for this tick ---
        let due_b: Vec<Vec<u8>> = {
            let (ready, rest): (Vec<_>, Vec<_>) =
                link.to_b.drain(..).partition(|(at, _)| *at <= now);
            link.to_b = rest;
            ready.into_iter().map(|(_, d)| d).collect()
        };
        for dg in due_b {
            match b.recv(&dg, now, &mut media) {
                Recv::NewCall => {
                    // Answerer accepts and answers at once (a node link).
                    b.accept(now).unwrap();
                    b.answer(now).unwrap();
                    b_answered_sent = true;
                }
                Recv::Voice(n) => voice_bytes_at_b += n,
                Recv::Hungup => b_hungup = true,
                _ => {}
            }
        }

        let due_a: Vec<Vec<u8>> = {
            let (ready, rest): (Vec<_>, Vec<_>) =
                link.to_a.drain(..).partition(|(at, _)| *at <= now);
            link.to_a = rest;
            ready.into_iter().map(|(_, d)| d).collect()
        };
        for dg in due_a {
            match a.recv(&dg, now, &mut media) {
                Recv::Accepted => b_accepted = true,
                Recv::Answered => a_got_answered = true,
                Recv::Voice(n) => voice_bytes_at_a += n,
                Recv::Lag(rtt) => lag_seen = Some(rtt),
                Recv::Hungup => a_hungup = true,
                _ => {}
            }
        }

        if a.state() == State::Up {
            a_was_up = true;
        }
        if b.state() == State::Up {
            b_was_up = true;
        }

        // --- once the call is up, exchange some voice and a lag probe ---
        if a.state() == State::Up && b.state() == State::Up {
            if voice_bytes_at_b < 320 {
                // 20 ms of silence-ish mu-law (0xFF).
                let audio = [0xFFu8; 160];
                if let Ok(n) = a.send_voice(now, &audio, &mut scratch) {
                    link.a_to_b(now, &scratch[..n]);
                }
                let audio_b = [0xFEu8; 160];
                if let Ok(n) = b.send_voice(now, &audio_b, &mut scratch) {
                    link.b_to_a(now, &scratch[..n]);
                }
            }
            if lag_seen.is_none() && voice_bytes_at_b >= 160 {
                a.lagrq(now).unwrap();
            }
            // After enough voice and a lag measurement, A hangs up.
            if !hangup_requested && voice_bytes_at_b >= 320 && lag_seen.is_some() {
                a.hangup(now, b"done").unwrap();
                hangup_requested = true;
            }
        }

        // --- drain both sides (new frames + due retransmissions) ---
        while let Some(n) = a.drain(now, &mut scratch) {
            link.a_to_b(now, &scratch[..n]);
        }
        while let Some(n) = b.drain(now, &mut scratch) {
            link.b_to_a(now, &scratch[..n]);
        }

        if a_hungup || (b_hungup && a.state() == State::Hungup) {
            // Let a few more ticks run so the final ACKs flow.
            if t > 5 && !a.has_unacked() && !b.has_unacked() {
                break;
            }
        }
    }

    assert!(b_answered_sent, "answerer never saw the NEW");
    assert!(b_accepted, "caller never saw ACCEPT");
    assert!(a_got_answered, "caller never saw ANSWER");
    assert!(a_was_up && b_was_up, "both ends should have reached Up");
    assert!(voice_bytes_at_b >= 320, "too little voice reached B");
    assert!(voice_bytes_at_a >= 160, "too little voice reached A");
    assert!(lag_seen.is_some(), "no lag measurement");
    assert!(b_hungup, "answerer never saw HANGUP");
    assert!(
        link.dropped > 0,
        "the link dropped nothing; not a loss test"
    );
    // Nothing reliable left unacknowledged on either side.
    assert!(
        !a.has_unacked() && !b.has_unacked(),
        "unacked frames remain"
    );
}

#[test]
fn auth_challenge_response_sets_up_the_call() {
    // The shared secret both ends know. The answerer challenges; the caller
    // answers with MD5(challenge || password); the answerer verifies it,
    // then accepts and answers. No loss here: this checks the auth
    // exchange itself.
    let mut a = Call::new(Role::Caller, 11, 0, cfg());
    a.set_password(b"secret");
    let mut b = Call::new(Role::Answerer, 22, 0, cfg());
    b.set_password(b"secret");

    a.new_call(0, b"W1BAW", b"2001").unwrap();

    let mut scratch = [0u8; 1024];
    let mut media = [0u8; 512];
    let mut a_authed = false;
    let mut auth_failed = false;

    for t in 0..400u32 {
        let now = t;
        // Drain both sides into per-direction lists, then deliver.
        let mut tob = Vec::new();
        let mut toa = Vec::new();
        while let Some(n) = a.drain(now, &mut scratch) {
            tob.push(scratch[..n].to_vec());
        }
        while let Some(n) = b.drain(now, &mut scratch) {
            toa.push(scratch[..n].to_vec());
        }
        for dg in tob {
            match b.recv(&dg, now, &mut media) {
                Recv::NewCall => b.auth_request(now, b"349594").unwrap(),
                Recv::Authenticated => {
                    b.accept(now).unwrap();
                    b.answer(now).unwrap();
                }
                Recv::AuthFailed => auth_failed = true,
                _ => {}
            }
        }
        for dg in toa {
            if let Recv::AuthChallenged = a.recv(&dg, now, &mut media) {
                a_authed = true;
            }
        }
        if a.state() == State::Up && b.state() == State::Up {
            break;
        }
    }

    assert!(!auth_failed, "the correct password was rejected");
    assert!(a_authed, "caller never saw the challenge");
    assert_eq!(a.state(), State::Up, "caller not up after auth");
    assert_eq!(b.state(), State::Up, "answerer not up after auth");
}

#[test]
fn a_wrong_password_fails_authentication() {
    let mut a = Call::new(Role::Caller, 11, 0, cfg());
    a.set_password(b"wrong");
    let mut b = Call::new(Role::Answerer, 22, 0, cfg());
    b.set_password(b"secret");
    a.new_call(0, b"W1BAW", b"2001").unwrap();

    let mut scratch = [0u8; 1024];
    let mut media = [0u8; 512];
    let mut failed = false;
    for t in 0..100u32 {
        let now = t;
        let mut tob = Vec::new();
        let mut toa = Vec::new();
        while let Some(n) = a.drain(now, &mut scratch) {
            tob.push(scratch[..n].to_vec());
        }
        while let Some(n) = b.drain(now, &mut scratch) {
            toa.push(scratch[..n].to_vec());
        }
        for dg in tob {
            match b.recv(&dg, now, &mut media) {
                Recv::NewCall => b.auth_request(now, b"349594").unwrap(),
                Recv::Authenticated => b.accept(now).unwrap(),
                Recv::AuthFailed => {
                    failed = true;
                    b.reject(now, b"bad auth").unwrap();
                }
                _ => {}
            }
        }
        for dg in toa {
            let _ = a.recv(&dg, now, &mut media);
        }
        if failed {
            break;
        }
    }
    assert!(failed, "a wrong password should fail the MD5 check");
    assert_ne!(b.state(), State::Up);
}

#[test]
fn reject_is_seen_by_the_caller() {
    let mut a = Call::new(Role::Caller, 1, 0, cfg());
    let mut b = Call::new(Role::Answerer, 2, 0, cfg());
    a.new_call(0, b"W1BAW", b"2001").unwrap();
    let mut scratch = [0u8; 1024];
    let mut media = [0u8; 64];
    let mut rejected = false;
    for t in 0..100u32 {
        let now = t;
        let mut tob = Vec::new();
        let mut toa = Vec::new();
        while let Some(n) = a.drain(now, &mut scratch) {
            tob.push(scratch[..n].to_vec());
        }
        while let Some(n) = b.drain(now, &mut scratch) {
            toa.push(scratch[..n].to_vec());
        }
        for dg in tob {
            if let Recv::NewCall = b.recv(&dg, now, &mut media) {
                b.reject(now, b"busy").unwrap();
            }
        }
        for dg in toa {
            if let Recv::Rejected = a.recv(&dg, now, &mut media) {
                rejected = true;
            }
        }
        if rejected {
            break;
        }
    }
    assert!(rejected);
    assert_eq!(a.state(), State::Rejected);
}
