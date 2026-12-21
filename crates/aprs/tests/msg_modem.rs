//! Two stations exchange messages through the real AFSK 1200 modem
//! (modulator -> ideal FM discriminator with noise -> demodulator, HDLC,
//! AX.25) with random whole-frame loss. Every message must be shown once
//! at the far end, and every sender must end acked or given up.
//! Made-up calls only.
mod common;
use aprs::afsk::Modulator;
use aprs::ax25::{encode_ui, Addr, Frame};
use aprs::msgbox::{MsgBox, OutState, Rx};
use aprs::{Aprs, DISC_PER_HZ, SAMPLE_RATE};
use common::Rng;

struct Station {
    call: &'static str,
    addr: Addr,
    rx: Aprs,
    box_: MsgBox,
    dups: usize,
}

impl Station {
    fn new(call: &'static str) -> Station {
        let mut rx = Aprs::new();
        rx.init();
        let mut box_ = MsgBox::new();
        assert!(box_.set_call(call.as_bytes()));
        Station {
            call,
            addr: Addr::parse(call).unwrap(),
            rx,
            box_,
            dups: 0,
        }
    }
}

/// The discriminator samples for one UI frame from `src`, with noise and
/// idle before and after.
fn air(src: &Addr, info: &[u8], rng: &mut Rng) -> Vec<i16> {
    let dst = Addr::parse("APZ705").unwrap();
    let mut frame = [0u8; 400];
    let n = encode_ui(&dst, src, &[], info, &mut frame).unwrap();
    let mut m = Modulator::new();
    m.init();
    assert!(m.send(&frame[..n]));
    let mut v: Vec<i16> = (0..1200).map(|_| (rng.gauss() * 300.0) as i16).collect();
    while m.busy() {
        let hz = m.next_hz() as f64 + rng.gauss() * 150.0;
        v.push((hz * DISC_PER_HZ as f64).clamp(-32767.0, 32767.0) as i16);
    }
    v.extend((0..1200).map(|_| (rng.gauss() * 300.0) as i16));
    v
}

/// Demodulate and hand every good frame to the station's message box.
fn hear(st: &mut Station, samples: &[i16], now: u32) -> usize {
    let mut frames: Vec<Vec<u8>> = Vec::new();
    st.rx.rx_samples(samples, &mut |f| frames.push(f.to_vec()));
    for f in &frames {
        let fr = Frame::decode(f).unwrap();
        let src = fr.src.to_string();
        if st.box_.receive(src.as_bytes(), fr.info, now) == Rx::Duplicate {
            st.dups += 1;
        }
    }
    frames.len()
}

fn run(seed: u64, loss: f64) -> (usize, usize, usize) {
    let mut rng = Rng(seed);
    let mut st = [Station::new("N0CALL-7"), Station::new("KX0AAA")];
    let texts: [[&str; 4]; 2] = [
        [
            "Hello from 7",
            "Are you on 2m?",
            "QSY 146.52",
            "73 de N0CALL",
        ],
        ["Hi back", "Yes on 2m", "OK see you there", "73 de KX0AAA"],
    ];
    let mut slots = [Vec::new(), Vec::new()];
    for s in 0..2 {
        let to = st[1 - s].call;
        for (k, t) in texts[s].iter().enumerate() {
            // Spread the sends over the first few minutes.
            let at = (k as u32) * 40_000 + s as u32 * 7_000;
            slots[s].push((at, *t, to));
        }
    }
    let mut queued = [Vec::new(), Vec::new()];
    let mut now: u32 = 0;
    let mut dropped = 0usize;
    let mut sent = 0usize;
    while now < 3 * 3_600_000 {
        for s in 0..2 {
            while let Some(&(at, t, to)) = slots[s].first() {
                if at > now {
                    break;
                }
                let slot = st[s].box_.send(to.as_bytes(), t.as_bytes(), now).unwrap();
                queued[s].push((slot, t));
                slots[s].remove(0);
            }
        }
        // Each station sends what is due; the channel is shared, so time
        // moves on by each frame's airtime.
        for s in 0..2 {
            while let Some(f) = st[s].box_.tick(now) {
                let samples = air(&st[s].addr, f.bytes(), &mut rng);
                let airtime = (samples.len() as u64 * 1000 / SAMPLE_RATE as u64) as u32;
                now += airtime;
                assert!(st[s].box_.sent(f.token, now));
                sent += 1;
                if rng.uniform() < loss {
                    dropped += 1;
                    continue;
                }
                let (a, b) = st.split_at_mut(1);
                let other = if s == 0 { &mut b[0] } else { &mut a[0] };
                assert_eq!(hear(other, &samples, now), 1, "a clean frame decodes");
            }
        }
        let settled = (0..2).all(|s| {
            slots[s].is_empty()
                && queued[s].iter().all(|&(slot, _)| {
                    let o = st[s].box_.out_get(slot).unwrap();
                    matches!(o.state, OutState::Acked | OutState::GaveUp)
                })
        }) && st.iter().all(|x| x.box_.acks_pending() == 0);
        if settled {
            break;
        }
        now += 1000;
    }
    let mut acked = 0;
    for s in 0..2 {
        // Every sender ends acked or given up.
        for &(slot, t) in &queued[s] {
            let o = st[s].box_.out_get(slot).unwrap();
            assert!(
                matches!(o.state, OutState::Acked | OutState::GaveUp),
                "seed {seed}: {t:?} {:?}",
                o.state
            );
            acked += (o.state == OutState::Acked) as usize;
        }
        // The far end shows every message exactly once.
        let far = &st[1 - s].box_;
        for t in texts[s] {
            let n = (0..aprs::msgbox::INBOX)
                .filter_map(|i| far.in_get(i))
                .filter(|m| m.text.as_bytes() == t.as_bytes())
                .count();
            // Never twice; at least once whenever the sender got an ack
            // (always, unless every copy was lost).
            let got_ack = queued[s].iter().any(|&(slot, q)| {
                q == t && st[s].box_.out_get(slot).unwrap().state == OutState::Acked
            });
            assert!(n <= 1, "seed {seed}: {t:?} shown {n} times");
            if got_ack || loss < 0.4 {
                assert_eq!(n, 1, "seed {seed}: {t:?} shown {n} times");
            }
        }
    }
    let dups = st[0].dups + st[1].dups;
    println!(
        "seed {seed} loss {loss}: {sent} frames, {dropped} lost, {dups} duplicates, {acked}/8 acked, done at {} s",
        now / 1000
    );
    (acked, dropped, dups)
}

#[test]
fn clean_channel_everything_acked() {
    let (acked, dropped, dups) = run(1, 0.0);
    assert_eq!(dups, 0);
    assert_eq!(dropped, 0);
    assert_eq!(acked, 8);
}

#[test]
fn lossy_channel_each_message_once() {
    let mut total_acked = 0;
    let mut total_dropped = 0;
    for seed in 2..8 {
        let (a, d, _) = run(seed, 0.3);
        total_acked += a;
        total_dropped += d;
    }
    // Losses really happened, and nearly everything still got through
    // and was acknowledged (a give-up needs 7 failed rounds in a row).
    assert!(total_dropped > 10, "{total_dropped}");
    assert!(total_acked >= 6 * 8 - 2, "{total_acked}");
}

#[test]
fn harsh_channel_never_twice() {
    let mut dups = 0;
    let mut acked = 0;
    for seed in 20..30 {
        let (a, _, d) = run(seed, 0.5);
        acked += a;
        dups += d;
    }
    // Lost acks made the senders retry, and the copies were suppressed.
    assert!(dups > 10, "{dups}");
    assert!(acked >= 10 * 8 * 3 / 4, "{acked}");
}
