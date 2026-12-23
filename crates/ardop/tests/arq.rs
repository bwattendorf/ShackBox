//! Two of our ARQ stations talking through our modulator and demodulator
//! over a simulated half-duplex channel: white noise, whole transmissions
//! lost at random, a tuning offset.

use ardop::arq::{Arq, Config, Event, State};
use ardop::frames::{Bandwidth, BandwidthSetting};
use ardop::rx::Demodulator;
use ardop::station::StationId;
use ardop::tx::Modulator;

struct Rng(u64);
impl Rng {
    fn next_u64(&mut self) -> u64 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        self.0 >> 11
    }
    fn uniform(&mut self) -> f64 {
        (self.next_u64() as f64 + 0.5) / (1u64 << 53) as f64
    }
    fn gauss(&mut self) -> f64 {
        let (u, v) = (self.uniform(), self.uniform());
        (-2.0 * u.ln()).sqrt() * (2.0 * std::f64::consts::PI * v).cos()
    }
}

struct Station {
    arq: Arq,
    tx: Box<Modulator>,
    rx: Box<Demodulator>,
    sending: bool,
    /// This transmission will not reach the other station.
    lost: bool,
    events: Vec<Event>,
    got: Vec<u8>,
}

impl Station {
    fn new(call: &str, bw: Bandwidth, forced: bool) -> Station {
        let id = StationId::parse(call.as_bytes()).unwrap();
        Station {
            arq: Arq::new(Config::new(
                id,
                BandwidthSetting {
                    bandwidth: bw,
                    forced,
                },
            )),
            tx: Box::new(Modulator::new()),
            rx: Box::new(Demodulator::new()),
            sending: false,
            lost: false,
            events: vec![],
            got: vec![],
        }
    }
}

struct Channel {
    rng: Rng,
    /// Noise standard deviation (samples).
    sigma: f64,
    /// Chance that a transmission is lost.
    loss: f64,
    now_ms: u64,
}

const BLOCK: usize = 120; // 10 ms

/// S/N in 3 kHz to noise sigma for our modulator's output (power measured
/// on a 2000 Hz frame, about 6.2e7).
fn sigma_for(snr_db: f64) -> f64 {
    let p = 6.2e7;
    (2.0 * p / 10f64.powf(snr_db / 10.0)).sqrt()
}

/// Run until `done` or `max_s` seconds of channel time.
fn run(
    a: &mut Station,
    b: &mut Station,
    ch: &mut Channel,
    max_s: u64,
    done: &mut dyn FnMut(&mut Station, &mut Station) -> bool,
) {
    let mut out_a = [0i16; BLOCK];
    let mut out_b = [0i16; BLOCK];
    while ch.now_ms < max_s * 1000 {
        if done(a, b) {
            return;
        }
        let now = ch.now_ms;
        for (s, out) in [(&mut *a, &mut out_a), (&mut *b, &mut out_b)] {
            out.fill(0);
            if !s.sending {
                let busy = s.rx.busy();
                if let Some(f) = s.arq.poll(now, busy) {
                    let bytes = f.as_slice().to_vec();
                    if s.tx.start(&bytes, 240).is_ok() {
                        s.sending = true;
                        s.lost = ch.rng.uniform() < ch.loss;
                        // half duplex: drop whatever was being received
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
        // Each receiver hears the other transmitter plus noise; nothing
        // while transmitting itself.
        let (lost_a, lost_b) = (a.lost, b.lost);
        for (rx, out, lost) in [(&mut *a, &out_b, lost_b), (&mut *b, &out_a, lost_a)] {
            if rx.sending {
                continue;
            }
            let mut buf = [0i16; BLOCK];
            for (i, v) in buf.iter_mut().enumerate() {
                let s = if lost { 0.0 } else { out[i] as f64 };
                *v = (s + ch.sigma * ch.rng.gauss())
                    .round()
                    .clamp(-32768.0, 32767.0) as i16;
            }
            let mut frames = vec![];
            rx.rx.push(&buf, &mut |f| frames.push(f.clone()));
            for f in &frames {
                rx.arq.on_frame(f, now);
            }
            let s = rx.arq.sessions();
            rx.rx.set_sessions(&s);
            let mut tmp = [0u8; 512];
            loop {
                let n = rx.arq.read(&mut tmp);
                if n == 0 {
                    break;
                }
                rx.got.extend_from_slice(&tmp[..n]);
            }
            while let Some(e) = rx.arq.next_event() {
                rx.events.push(e);
            }
        }
        ch.now_ms += 10;
    }
}

fn channel(seed: u64, snr_db: f64, loss: f64) -> Channel {
    Channel {
        rng: Rng(seed),
        sigma: sigma_for(snr_db),
        loss,
        now_ms: 0,
    }
}

fn data(seed: u64, n: usize) -> Vec<u8> {
    let mut r = Rng(seed);
    (0..n).map(|_| r.next_u64() as u8).collect()
}

fn connected(s: &Station) -> Option<Bandwidth> {
    s.events.iter().find_map(|e| match e {
        Event::Connected { bandwidth, .. } => Some(*bandwidth),
        _ => None,
    })
}

fn connect(a: &mut Station, b: &mut Station, ch: &mut Channel) {
    let target = b.arq.config().mycall;
    assert!(a.arq.connect(&target, ch.now_ms));
    run(a, b, ch, ch.now_ms / 1000 + 60, &mut |a, b| {
        a.arq.state().connected() && b.arq.state().connected()
    });
    assert!(
        a.arq.state().connected() && b.arq.state().connected(),
        "not connected: {:?} {:?}",
        a.events,
        b.events
    );
}

fn disconnect(a: &mut Station, b: &mut Station, ch: &mut Channel) {
    a.arq.disconnect(ch.now_ms);
    run(a, b, ch, ch.now_ms / 1000 + 60, &mut |a, b| {
        a.arq.state() == State::Disc && b.arq.state() == State::Disc
    });
    assert_eq!(a.arq.state(), State::Disc);
    assert_eq!(b.arq.state(), State::Disc);
    assert!(a.events.contains(&Event::Disconnected));
    assert!(b.events.contains(&Event::Disconnected));
}

#[test]
fn connect_send_disconnect_2000_hz() {
    let mut a = Station::new("W1BAW-7", Bandwidth::B2000, false);
    let mut b = Station::new("N0CALL", Bandwidth::B2000, false);
    let mut ch = channel(1, 30.0, 0.0);
    connect(&mut a, &mut b, &mut ch);
    assert_eq!(connected(&a), Some(Bandwidth::B2000));
    assert_eq!(connected(&b), Some(Bandwidth::B2000));
    let msg = data(10, 4000);
    assert_eq!(a.arq.send(&msg), msg.len());
    let t0 = ch.now_ms;
    run(&mut a, &mut b, &mut ch, 400, &mut |_, b| {
        b.got.len() >= 4000
    });
    assert_eq!(b.got, msg);
    let st = a.arq.stats();
    println!("4000 bytes in {} s, {:?}", (ch.now_ms - t0) / 1000, st);
    assert!(st.shifts_up >= 1, "{st:?}");
    disconnect(&mut a, &mut b, &mut ch);
}

#[test]
fn both_ways_with_losses_and_noise_500_hz() {
    let mut a = Station::new("W1BAW", Bandwidth::B500, false);
    let mut b = Station::new("N0CALL-3", Bandwidth::B2000, false);
    let mut ch = channel(2, 12.0, 0.2);
    connect(&mut a, &mut b, &mut ch);
    assert_eq!(connected(&a), Some(Bandwidth::B500));
    assert_eq!(connected(&b), Some(Bandwidth::B500));
    let ab = data(20, 1500);
    let ba = data(21, 700);
    a.arq.send(&ab);
    run(&mut a, &mut b, &mut ch, 900, &mut |_, b| {
        b.got.len() >= 1500
    });
    assert_eq!(b.got, ab);
    // B now has data: it BREAKs and sends it back.
    b.arq.send(&ba);
    run(&mut a, &mut b, &mut ch, 1500, &mut |a, _| {
        a.got.len() >= 700
    });
    assert_eq!(a.got, ba);
    assert!(b.events.contains(&Event::NowIss), "{:?}", b.events);
    assert!(a.events.contains(&Event::NowIrs), "{:?}", a.events);
    println!("A {:?}\nB {:?}", a.arq.stats(), b.arq.stats());
    assert!(a.arq.stats().repeats > 0);
    disconnect(&mut a, &mut b, &mut ch);
}

#[test]
fn bandwidth_negotiation_and_refusal() {
    // their maximum below our forced value: ConRejBW
    let mut a = Station::new("W1BAW", Bandwidth::B2000, true);
    let mut b = Station::new("N0CALL", Bandwidth::B500, false);
    let mut ch = channel(3, 30.0, 0.0);
    let target = b.arq.config().mycall;
    assert!(a.arq.connect(&target, 0));
    run(&mut a, &mut b, &mut ch, 30, &mut |a, _| {
        a.arq.state() == State::Disc
    });
    assert_eq!(a.events, vec![Event::Rejected(ardop::frames::CON_REJ_BW)]);
    assert_eq!(b.arq.state(), State::Disc);
    // forced 1000 against a 2000 maximum: 1000
    let mut a = Station::new("W1BAW", Bandwidth::B1000, true);
    let mut b = Station::new("N0CALL", Bandwidth::B2000, false);
    connect(&mut a, &mut b, &mut ch);
    assert_eq!(connected(&a), Some(Bandwidth::B1000));
    assert_eq!(connected(&b), Some(Bandwidth::B1000));
}

#[test]
fn nobody_answers() {
    let mut a = Station::new("W1BAW", Bandwidth::B500, false);
    let mut b = Station::new("N0CALL", Bandwidth::B500, false);
    let mut cfg = *b.arq.config();
    cfg.listen = false;
    b.arq.set_config(cfg);
    let mut ch = channel(4, 30.0, 0.0);
    let target = b.arq.config().mycall;
    assert!(a.arq.connect(&target, 0));
    run(&mut a, &mut b, &mut ch, 60, &mut |a, _| {
        a.arq.state() == State::Disc
    });
    assert_eq!(a.events, vec![Event::ConnectFailed]);
    assert_eq!(a.arq.stats().frames_sent, 5);
    // a call to someone else is not answered either
    let mut c = Station::new("W1BAW", Bandwidth::B500, false);
    let mut d = Station::new("N0CALL-5", Bandwidth::B500, false);
    let other = StationId::parse(b"N0CALL").unwrap();
    let mut ch = channel(5, 30.0, 0.0);
    assert!(c.arq.connect(&other, 0));
    run(&mut c, &mut d, &mut ch, 60, &mut |c, _| {
        c.arq.state() == State::Disc
    });
    assert_eq!(c.events, vec![Event::ConnectFailed]);
    assert_eq!(d.arq.stats().frames_sent, 0);
}

#[test]
fn other_station_vanishes() {
    let mut a = Station::new("W1BAW", Bandwidth::B500, false);
    let mut b = Station::new("N0CALL", Bandwidth::B500, false);
    for s in [&mut a, &mut b] {
        let mut cfg = *s.arq.config();
        cfg.timeout_ms = 20_000;
        s.arq.set_config(cfg);
    }
    let mut ch = channel(6, 30.0, 0.0);
    connect(&mut a, &mut b, &mut ch);
    // B goes silent for good: every transmission lost from now on
    ch.loss = 1.0;
    let t0 = ch.now_ms;
    run(&mut a, &mut b, &mut ch, t0 / 1000 + 60, &mut |a, b| {
        a.arq.state() == State::Disc && b.arq.state() == State::Disc
    });
    assert!(a.events.contains(&Event::TimedOut), "{:?}", a.events);
    assert!(b.events.contains(&Event::TimedOut), "{:?}", b.events);
    assert!(ch.now_ms - t0 >= 20_000);
}

#[test]
fn shifts_down_when_the_channel_is_poor() {
    let mut a = Station::new("W1BAW", Bandwidth::B2000, false);
    let mut b = Station::new("N0CALL", Bandwidth::B2000, false);
    let mut ch = channel(7, -3.0, 0.1);
    connect(&mut a, &mut b, &mut ch);
    let msg = data(30, 800);
    a.arq.send(&msg);
    run(&mut a, &mut b, &mut ch, 900, &mut |_, b| b.got.len() >= 800);
    assert_eq!(b.got, msg);
    let st = a.arq.stats();
    println!("{st:?}, mode now {}", ardop::frames::name(a.arq.mode()));
    assert!(st.naks >= 1 && st.shifts_down >= 1, "{st:?}");
}
