//! Whole B2F sessions over the two links the radio will use, simulated:
//! ARDOP ARQ through our own modulator and demodulator over a noisy,
//! lossy half-duplex audio channel (the harness of crates/ardop/tests/
//! arq.rs), and AX.25 connected mode over a channel that loses frames
//! (the harness of crates/ax25link/tests/link.rs). Nothing is
//! transmitted: the "air" is a buffer.

mod common;
use common::*;
use winlink::session::{Config, Event, Role, Session, State};

fn sessions() -> (Session, Session) {
    let mut c = Config::new(Role::Client, b"N0CALL");
    c.set_target(b"N0GATE");
    let mut g = Config::new(Role::Gateway, b"N0GATE");
    g.set_challenge(b"47110815");
    (Session::new(c), Session::new(g))
}

/// A reliable byte link as the firmware sees one.
trait ByteLink {
    fn room(&self) -> usize;
    fn send(&mut self, d: &[u8]) -> usize;
    fn read(&mut self, o: &mut [u8]) -> usize;
}

impl ByteLink for ardop::arq::Arq {
    fn room(&self) -> usize {
        self.tx_free()
    }
    fn send(&mut self, d: &[u8]) -> usize {
        ardop::arq::Arq::send(self, d)
    }
    fn read(&mut self, o: &mut [u8]) -> usize {
        ardop::arq::Arq::read(self, o)
    }
}

impl ByteLink for ax25link::Link {
    fn room(&self) -> usize {
        self.send_room()
    }
    fn send(&mut self, d: &[u8]) -> usize {
        ax25link::Link::send(self, d)
    }
    fn read(&mut self, o: &mut [u8]) -> usize {
        ax25link::Link::read(self, o)
    }
}

/// Move bytes between a session and a link: as much as the link will
/// take now, and everything it received.
fn shuttle<L: ByteLink>(s: &mut Session, st: &mut MemStore, link: &mut L) {
    let mut buf = [0u8; 512];
    let room = link.room().min(512);
    let n = s.poll_tx(&mut buf[..room], st);
    if n > 0 {
        assert_eq!(link.send(&buf[..n]), n, "link took less than its room");
    }
    loop {
        let n = link.read(&mut buf);
        if n == 0 {
            break;
        }
        s.on_rx(&buf[..n], st);
    }
}

/// (mid, message) pairs.
type Mail = Vec<(String, Vec<u8>)>;

fn mail() -> (MemStore, MemStore, Mail, Mail) {
    let mut cs = MemStore {
        password: Some(PASSWORD.to_vec()),
        ..Default::default()
    };
    let mut gs = MemStore {
        password: Some(PASSWORD.to_vec()),
        ..Default::default()
    };
    let mut rng = Rng(21);
    let mut up = vec![];
    for i in 0..2 {
        let mid = format!("UP{i:010}");
        up.push((
            mid.clone(),
            cs.add(
                mid.as_bytes(),
                b"Position and status",
                &rng.text(600 + 500 * i),
            ),
        ));
    }
    let mut down = vec![];
    let mid = "DOWN00000001".to_string();
    down.push((
        mid.clone(),
        gs.add(mid.as_bytes(), b"Weather", &rng.text(1500)),
    ));
    (cs, gs, up, down)
}

fn check(cs: &MemStore, gs: &MemStore, up: &[(String, Vec<u8>)], down: &[(String, Vec<u8>)]) {
    for (mid, raw) in up {
        assert_eq!(gs.received(mid.as_bytes()).as_ref(), Some(raw), "{mid}");
    }
    for (mid, raw) in down {
        assert_eq!(cs.received(mid.as_bytes()).as_ref(), Some(raw), "{mid}");
    }
    assert!(cs.outbox.is_empty() && gs.outbox.is_empty());
}

// ---------------- ARDOP ----------------

mod ardop_sim {
    use ardop::arq::{Arq, Config, Event};
    use ardop::frames::{Bandwidth, BandwidthSetting};
    use ardop::rx::Demodulator;
    use ardop::station::StationId;
    use ardop::tx::Modulator;

    pub struct Station {
        pub arq: Arq,
        tx: Box<Modulator>,
        rx: Box<Demodulator>,
        sending: bool,
        lost: bool,
        pub events: Vec<Event>,
        /// This station's leader, ms.
        pub leader: u16,
        /// How long after a frame it takes to answer, ms (a PC's sound
        /// card, a slow relay).
        pub turnaround: u64,
        hold: u64,
    }

    impl Station {
        pub fn new(call: &str, bw: Bandwidth) -> Station {
            let id = StationId::parse(call.as_bytes()).unwrap();
            Station {
                arq: Arq::new(Config::new(
                    id,
                    BandwidthSetting {
                        bandwidth: bw,
                        forced: false,
                    },
                )),
                tx: Box::new(Modulator::new()),
                rx: Box::new(Demodulator::new()),
                sending: false,
                lost: false,
                events: vec![],
                leader: 240,
                turnaround: 0,
                hold: 0,
            }
        }
    }

    pub struct Rng(pub u64);
    impl Rng {
        fn next_u64(&mut self) -> u64 {
            self.0 = self
                .0
                .wrapping_mul(6364136223846793005)
                .wrapping_add(1442695040888963407);
            self.0 >> 11
        }
        pub fn uniform(&mut self) -> f64 {
            (self.next_u64() as f64 + 0.5) / (1u64 << 53) as f64
        }
        fn gauss(&mut self) -> f64 {
            let (u, v) = (self.uniform(), self.uniform());
            (-2.0 * u.ln()).sqrt() * (2.0 * std::f64::consts::PI * v).cos()
        }
    }

    pub const BLOCK: usize = 120; // 10 ms at 12 kHz

    /// One 10 ms step of the half-duplex audio channel.
    pub fn step(a: &mut Station, b: &mut Station, now: u64, sigma: f64, loss: f64, rng: &mut Rng) {
        let mut out_a = [0i16; BLOCK];
        let mut out_b = [0i16; BLOCK];
        for (s, out) in [(&mut *a, &mut out_a), (&mut *b, &mut out_b)] {
            if !s.sending && now >= s.hold {
                let busy = s.rx.busy();
                if let Some(f) = s.arq.poll(now, busy) {
                    let bytes = f.as_slice().to_vec();
                    if s.tx.start(&bytes, s.leader).is_ok() {
                        s.sending = true;
                        s.lost = rng.uniform() < loss;
                        s.rx.reset();
                    }
                }
            }
            if s.sending {
                let n = s.tx.fill(out);
                if n < BLOCK {
                    s.sending = false;
                    s.arq.sent(now + 10);
                }
            }
            while let Some(e) = s.arq.next_event() {
                s.events.push(e);
            }
        }
        let (lost_a, lost_b) = (a.lost, b.lost);
        for (rx, out, lost) in [(&mut *a, &out_b, lost_b), (&mut *b, &out_a, lost_a)] {
            if rx.sending {
                continue;
            }
            let mut buf = [0i16; BLOCK];
            for (i, v) in buf.iter_mut().enumerate() {
                let s = if lost { 0.0 } else { out[i] as f64 };
                *v = (s + sigma * rng.gauss()).round().clamp(-32768.0, 32767.0) as i16;
            }
            let mut frames = vec![];
            rx.rx.push(&buf, &mut |f| frames.push(f.clone()));
            for f in &frames {
                rx.arq.on_frame(f, now);
                rx.hold = now + rx.turnaround;
            }
            let s = rx.arq.sessions();
            rx.rx.set_sessions(&s);
            while let Some(e) = rx.arq.next_event() {
                rx.events.push(e);
            }
        }
    }

    /// Noise sigma for an S/N in 3 kHz (as crates/ardop/tests/arq.rs).
    pub fn sigma_for(snr_db: f64) -> f64 {
        (2.0 * 6.2e7 / 10f64.powf(snr_db / 10.0)).sqrt()
    }
}

fn ardop_session(snr_db: f64, loss: f64, seed: u64) {
    use ardop_sim::*;
    let (mut cs, mut gs, up, down) = mail();
    let (mut c, mut g) = sessions();
    let mut a = Station::new("N0CALL", ardop::frames::Bandwidth::B2000);
    let mut b = Station::new("N0GATE", ardop::frames::Bandwidth::B2000);
    let mut rng = ardop_sim::Rng(seed);
    let sigma = sigma_for(snr_db);
    let target = b.arq.config().mycall;
    assert!(a.arq.connect(&target, 0));
    let mut now = 0u64;
    let (mut c_started, mut g_started) = (false, false);
    let mut disc_asked = false;
    while now < 1_800_000 {
        step(&mut a, &mut b, now, sigma, loss, &mut rng);
        now += 10;
        if !c_started && a.arq.state().connected() {
            c.start(now, &mut cs);
            c_started = true;
        }
        if !g_started && b.arq.state().connected() {
            g.start(now, &mut gs);
            g_started = true;
        }
        if c_started {
            shuttle(&mut c, &mut cs, &mut a.arq);
            c.tick(now, a.arq.tx_pending() == 0);
        }
        if g_started {
            shuttle(&mut g, &mut gs, &mut b.arq);
            g.tick(now, b.arq.tx_pending() == 0);
        }
        // the client hangs up once the session is over and its bytes are out
        if c.finished()
            && g.finished()
            && a.arq.tx_pending() == 0
            && b.arq.tx_pending() == 0
            && !disc_asked
        {
            a.arq.disconnect(now);
            disc_asked = true;
        }
        if disc_asked
            && a.arq.state() == ardop::arq::State::Disc
            && b.arq.state() == ardop::arq::State::Disc
        {
            break;
        }
    }
    assert_eq!(
        (c.state(), g.state()),
        (State::Done, State::Done),
        "client {} / gateway {}",
        text(c.error_text()),
        text(g.error_text())
    );
    check(&cs, &gs, &up, &down);
    assert!(disc_asked && a.arq.state() == ardop::arq::State::Disc);
    let st = a.arq.stats();
    println!(
        "ARDOP {snr_db} dB, loss {loss}: session over in {} s of channel time; client {st:?}",
        now / 1000
    );
    let ev = events(&mut c);
    assert!(
        ev.contains(&Event::LoggedIn) && ev.last() == Some(&Event::Done),
        "{ev:?}"
    );
}

#[test]
fn winlink_over_ardop_clean_channel() {
    ardop_session(30.0, 0.0, 1);
}

#[test]
fn winlink_over_ardop_noisy_lossy_channel() {
    ardop_session(12.0, 0.15, 2);
}

/// One session, our side as the firmware drives it (wl_run.c): the mail
/// over or the link gone, then DISC. `hang_up`: the gateway ends the ARDOP
/// session itself once it has this many bytes of ours. Returns our session.
fn with_gateway(
    cs: &mut MemStore,
    gs: &mut MemStore,
    gate: &mut ardop_sim::Station,
    hang_up: Option<u32>,
    seed: u64,
) -> Session {
    use ardop::arq::State as Arq;
    use ardop_sim::*;
    let (mut c, mut g) = sessions();
    let mut a = Station::new("N0CALL", ardop::frames::Bandwidth::B500);
    let mut rng = ardop_sim::Rng(seed);
    let target = gate.arq.config().mycall;
    assert!(a.arq.connect(&target, 0));
    let (mut c_on, mut g_on, mut over) = (false, false, false);
    let got0 = gate.arq.stats().bytes_received;
    for now in (0..3_600_000u64).step_by(10) {
        step(&mut a, gate, now, sigma_for(20.0), 0.05, &mut rng);
        if !c_on && a.arq.state().connected() {
            assert_eq!(a.arq.bandwidth().hz(), 500);
            c.start(now, cs);
            c_on = true;
        }
        if !g_on && gate.arq.state().connected() {
            g.start(now, gs);
            g_on = true;
        }
        if c_on {
            shuttle(&mut c, cs, &mut a.arq);
            c.tick(now, a.arq.tx_pending() == 0);
            if !a.arq.state().connected() {
                c.link_lost();
            }
        }
        if g_on {
            shuttle(&mut g, gs, &mut gate.arq);
            g.tick(now, gate.arq.tx_pending() == 0);
            if !gate.arq.state().connected() {
                g.link_lost();
            }
        }
        if hang_up.is_some_and(|n| gate.arq.stats().bytes_received - got0 >= n) {
            gate.arq.disconnect(now);
        }
        if c.finished() && a.arq.tx_pending() == 0 && !over {
            over = true;
            a.arq.disconnect(now);
        }
        if c.finished() && a.arq.state() == Arq::Disc && gate.arq.state() == Arq::Disc {
            break;
        }
    }
    assert_eq!(a.arq.state(), Arq::Disc);
    c
}

/// What a real gateway does and our own stations do not: a wider maximum
/// than ours, a leader of over a second, half a second before it answers;
/// more mail than one block holds, and a message with a file.
#[test]
fn winlink_over_ardop_slow_gateway_many_mails_and_a_file() {
    use ardop_sim::Station;
    let (mut cs, mut gs, mut up, mut down) = mail();
    let mut rng = Rng(77);
    for i in 0..5 {
        let mid = format!("MORE{i:08}");
        let raw = cs.add(mid.as_bytes(), b"Check-in", &rng.text(150));
        up.push((mid, raw));
    }
    for (box_, list, mid) in [
        (&mut cs, &mut up, "FILEUP000001"),
        (&mut gs, &mut down, "FILEDOWN0001"),
    ] {
        let file: Vec<u8> = (0..900).map(|_| rng.next() as u8).collect();
        let raw = make_message(
            mid.as_bytes(),
            b"Form",
            b"See the file.\r\n",
            &[(b"form.bin", &file)],
        );
        let c = compress(&raw);
        box_.outbox.push((
            mid.as_bytes().to_vec(),
            raw.len() as u32,
            c,
            b"Form".to_vec(),
        ));
        list.push((mid.to_string(), raw));
    }
    let mut gate = Station::new("N0GATE", ardop::frames::Bandwidth::B2000);
    gate.leader = 1400;
    gate.turnaround = 500;
    let c = with_gateway(&mut cs, &mut gs, &mut gate, None, 11);
    assert_eq!(c.state(), State::Done, "{}", text(c.error_text()));
    check(&cs, &gs, &up, &down);
}

/// The gateway hangs up in the middle of our mail: what was not confirmed
/// stays in the outbox, and the next session takes it, nothing twice.
#[test]
fn winlink_over_ardop_cut_by_the_gateway_then_again() {
    use ardop_sim::Station;
    let (mut cs, mut gs, up, down) = mail();
    let mut gate = Station::new("N0GATE", ardop::frames::Bandwidth::B500);
    let c = with_gateway(&mut cs, &mut gs, &mut gate, Some(700), 12);
    assert!(matches!(c.state(), State::Failed(_)), "{:?}", c.state());
    assert!(!cs.outbox.is_empty());
    let mut gate = Station::new("N0GATE", ardop::frames::Bandwidth::B500);
    let c = with_gateway(&mut cs, &mut gs, &mut gate, None, 13);
    assert_eq!(c.state(), State::Done, "{}", text(c.error_text()));
    check(&cs, &gs, &up, &down);
    for (mid, _) in &up {
        let n = gs.inbox.iter().filter(|(m, _)| m == mid.as_bytes()).count();
        assert_eq!(n, 1, "{mid}");
    }
}

// ---------------- AX.25 ----------------

fn ax25_session(loss_pct: u32, paclen: u16, seed: u64) {
    use aprs::ax25::Addr;
    use ax25link::{Config as LinkConfig, Link, State as LinkState};
    let (mut cs, mut gs, up, down) = mail();
    let (mut c, mut g) = sessions();
    let mut cfg = LinkConfig::DEFAULT;
    cfg.paclen = paclen;
    let mut a = Link::new(Addr::parse("N0CALL").unwrap(), cfg);
    let mut b = Link::new(Addr::parse("N0GATE-10").unwrap(), cfg);
    b.listen(true);
    let mut rng = Rng(seed);
    assert!(a.connect(Addr::parse("N0GATE-10").unwrap(), &[]));
    let mut now = 0u64;
    let (mut c_started, mut g_started) = (false, false);
    let mut frame = [0u8; 400];
    let mut disc = false;
    let mut frames = 0u32;
    while now < 3_600_000 {
        // frames each way, some lost
        while let Some(n) = a.poll_tx(&mut frame) {
            frames += 1;
            if rng.next() % 100 >= loss_pct as u64 {
                b.rx_frame(&frame[..n]);
            }
        }
        while let Some(n) = b.poll_tx(&mut frame) {
            frames += 1;
            if rng.next() % 100 >= loss_pct as u64 {
                a.rx_frame(&frame[..n]);
            }
        }
        a.tick(50);
        b.tick(50);
        now += 50;
        if !c_started && a.state() == LinkState::Connected {
            c.start(now, &mut cs);
            c_started = true;
        }
        if !g_started && b.state() == LinkState::Connected {
            g.start(now, &mut gs);
            g_started = true;
        }
        if c_started {
            shuttle(&mut c, &mut cs, &mut a);
            c.tick(now, a.idle());
        }
        if g_started {
            shuttle(&mut g, &mut gs, &mut b);
            g.tick(now, b.idle());
        }
        if c.finished() && g.finished() && a.idle() && b.idle() && !disc {
            a.disconnect();
            disc = true;
        }
        if disc && a.state() == LinkState::Disconnected && b.state() == LinkState::Disconnected {
            break;
        }
    }
    assert_eq!(
        (c.state(), g.state()),
        (State::Done, State::Done),
        "client {} / gateway {}",
        text(c.error_text()),
        text(g.error_text())
    );
    check(&cs, &gs, &up, &down);
    assert!(disc && a.state() == LinkState::Disconnected);
    println!(
        "AX.25 paclen {paclen}, loss {loss_pct}%: {} s, {frames} frames",
        now / 1000
    );
}

#[test]
fn winlink_over_ax25_clean() {
    ax25_session(0, 128, 3);
}

#[test]
fn winlink_over_ax25_losing_one_frame_in_ten() {
    ax25_session(10, 128, 4);
}

#[test]
fn winlink_over_ax25_small_packets() {
    ax25_session(5, 32, 5);
}
