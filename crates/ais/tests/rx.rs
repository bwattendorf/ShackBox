#![allow(clippy::unwrap_used)]
mod common;
use ais::msg::Message;
use ais::rx::Receiver;
use common::*;

fn fleet(seed: u64, n: usize) -> Vec<Vec<u8>> {
    let mut rng = Rng::new(seed);
    (0..n)
        .map(|k| {
            let mmsi = 200_000_000 + (rng.next() % 500_000_000) as u32;
            let lon = (rng.next() % 216_000_000) as i32 - 108_000_000;
            let lat = (rng.next() % 108_000_000) as i32 - 54_000_000;
            match k % 5 {
                0 | 1 => type1(
                    mmsi,
                    lon,
                    lat,
                    (rng.next() % 300) as u16,
                    (rng.next() % 3600) as u16,
                    77,
                    33,
                ),
                2 => type18(mmsi, lon, lat, 55, 1234),
                3 => type24a(mmsi, "SEA SPRITE"),
                _ => type5(mmsi, 9_000_001, "W1XYZ", "TEST VESSEL ONE", "BOSTON"),
            }
        })
        .collect()
}

fn run(air: &Air, sent: &[Vec<u8>]) -> (usize, Receiver) {
    let x = air.signal(sent);
    let mut rx = Receiver::new(air.rate).unwrap();
    let got = decode(&mut rx, &x);
    for g in &got {
        assert!(
            sent.iter().any(|s| s[..] == *g.bytes()),
            "a message that was not sent came out"
        );
    }
    (got.len(), rx)
}

#[test]
fn fields_of_each_type_from_the_air() {
    let lon = -70 * 600_000 - 123_456;
    let lat = 41 * 600_000 + 300_000;
    let sent = vec![
        type1(366_123_456, lon, lat, 123, 2715, 270, 12),
        type18(338_000_111, -lon, -lat, 55, 1234),
        type24a(338_000_111, "SEA SPRITE"),
        type24b(338_000_111, 37, "WDA1234", (12, 3, 2, 2)),
        type5(
            366_123_456,
            9_123_456,
            "WXY1234",
            "TEST VESSEL ONE",
            "BOSTON",
        ),
    ];
    let x = Air::new(48000).signal(&sent);
    let mut rx = Receiver::new(48000).unwrap();
    let got: Vec<Message> = decode(&mut rx, &x).iter().map(|r| r.msg).collect();
    assert_eq!(got.len(), 5);
    let m = &got[0];
    assert_eq!(
        (m.msg_type, m.mmsi, m.lon, m.lat, m.sog, m.cog, m.heading, m.second),
        (1, 366_123_456, lon, lat, 123, 2715, 270, 12)
    );
    assert!(m.has_pos && m.accuracy && m.rot == -128);
    let m = &got[1];
    assert_eq!(
        (m.msg_type, m.mmsi, m.lon, m.lat, m.sog, m.cog, m.heading, m.second),
        (18, 338_000_111, -lon, -lat, 55, 1234, 511, 42)
    );
    assert_eq!((got[2].part, got[2].name.as_str()), (0, "SEA SPRITE"));
    let m = &got[3];
    assert_eq!(
        (m.part, m.ship_type, m.callsign.as_str()),
        (1, 37, "WDA1234")
    );
    assert_eq!(
        (m.to_bow, m.to_stern, m.to_port, m.to_starboard),
        (12, 3, 2, 2)
    );
    let m = &got[4];
    assert_eq!(
        (
            m.msg_type,
            m.imo,
            m.callsign.as_str(),
            m.name.as_str(),
            m.destination.as_str()
        ),
        (5, 9_123_456, "WXY1234", "TEST VESSEL ONE", "BOSTON")
    );
    assert_eq!(
        (
            m.ship_type,
            m.to_bow,
            m.to_stern,
            m.to_port,
            m.to_starboard,
            m.draught
        ),
        (37, 10, 5, 2, 3, 25)
    );
    assert_eq!(
        (m.eta_month, m.eta_day, m.eta_hour, m.eta_minute),
        (7, 4, 18, 30)
    );
}

#[test]
fn position_not_available() {
    let sent = vec![type1(
        1,
        ais::msg::LON_NA,
        ais::msg::LAT_NA,
        1023,
        3600,
        511,
        60,
    )];
    let (_, mut rx) = (0, Receiver::new(48000).unwrap());
    let got = decode(&mut rx, &Air::new(48000).signal(&sent));
    assert_eq!(got.len(), 1);
    assert!(!got[0].msg.has_pos);
}

#[test]
fn clean_bursts_at_every_rate() {
    let sent = fleet(1, 20);
    for rate in [24000, 38400, 48000, 96000] {
        assert_eq!(run(&Air::new(rate), &sent).0, 20, "rate {rate}");
    }
    // A discriminator of the other polarity: NRZI only sees changes.
    let x: Vec<i16> = Air::new(48000)
        .signal(&sent)
        .iter()
        .map(|v| v.saturating_neg())
        .collect();
    let mut rx = Receiver::new(48000).unwrap();
    assert_eq!(decode(&mut rx, &x).len(), 20);
}

#[test]
fn bitwriter_handles_more_than_64_bits() {
    // A type-21 message needs 130 spare bits after the MMSI; the maker
    // builds them with W::u(0, 130). Emitting more than 64 bits must not
    // shift a u64 by 64+ (which panics). Bits above bit 63 are zero.
    let mut w = W::default();
    w.u(0, 130);
    assert_eq!(w.0.len(), 130);
    assert!(w.0.iter().all(|&b| b == 0));
    // High bits beyond a u64 are zero; the low bits still carry the value.
    let mut w = W::default();
    w.u(0b101, 65);
    assert_eq!(w.0.len(), 65);
    assert_eq!(w.0.first().copied(), Some(0)); // bit 64 (beyond the value) is zero
    assert_eq!(w.0.get(62..65), Some(&[1u8, 0, 1][..])); // the low three bits: 101
}

#[test]
fn other_types_give_type_and_mmsi() {
    let mut w = W::default();
    w.u(21, 6).u(0, 2).u(993_669_999, 30).u(0, 98 + 32);
    let sent = vec![w.bytes()];
    let mut rx = Receiver::new(48000).unwrap();
    let got = decode(&mut rx, &Air::new(48000).signal(&sent));
    assert_eq!(got.len(), 1);
    assert_eq!(
        (got[0].msg.msg_type, got[0].msg.mmsi, got[0].msg.has_pos),
        (21, 993_669_999, false)
    );
}

#[test]
fn transmitter_frequency_and_clock_errors() {
    let sent = fleet(2, 15);
    for (dc, ppm) in [
        (-800.0, 0.0),
        (800.0, 0.0),
        (-500.0, 50.0),
        (500.0, -50.0),
        (0.0, 200.0),
        (300.0, -200.0),
    ] {
        for rate in [24000, 48000] {
            let mut a = Air::new(rate);
            a.dc_hz = dc;
            a.ppm = ppm;
            a.seed = 7;
            let (n, _) = run(&a, &sent);
            assert_eq!(n, 15, "dc {dc} ppm {ppm} rate {rate}");
        }
    }
}

#[test]
fn bursts_back_to_back() {
    // No gap between bursts (two ships in neighbouring slots).
    // (Real slots leave a 24-bit buffer; this is harder.) A little
    // silence at the very end lets the last closing flag through.
    let sent = fleet(3, 8);
    for rate in [24000, 48000] {
        let mut a = Air::new(rate);
        a.gap = 0.0;
        let mut x = a.signal(&sent);
        x.extend([0i16; 200]);
        let mut rx = Receiver::new(rate).unwrap();
        assert_eq!(decode(&mut rx, &x).len(), 8, "rate {rate}");
    }
}

#[test]
fn noise_alone_gives_nothing() {
    let mut rng = Rng::new(4);
    for rate in [24000u32, 48000] {
        let mut rx = Receiver::new(rate).unwrap();
        let x: Vec<i16> = (0..rate * 20)
            .map(|_| (rng.gauss() * 5000.0) as i16)
            .collect();
        assert!(decode(&mut rx, &x).is_empty());
    }
}

#[test]
fn refuses_low_rates_and_counts_drops() {
    assert!(Receiver::new(16000).is_none());
    let sent = fleet(5, 10);
    let x = Air::new(48000).signal(&sent);
    let mut rx = Receiver::new(48000).unwrap();
    rx.push(&x);
    assert_eq!(rx.waiting(), ais::rx::QUEUE);
    assert_eq!(rx.counts().dropped, 2);
    assert_eq!(rx.counts().frames, 10);
    let first = rx.read().unwrap();
    assert_eq!(first.bytes(), &sent[0][..]);
    println!("Receiver {} bytes", std::mem::size_of::<Receiver>());
    assert!(std::mem::size_of::<Receiver>() < 4096);
}

/// Bursts intact against SNR at the discriminator (half the bit rate);
/// run with --nocapture for the table.
#[test]
fn noise_sweep() {
    let sent = fleet(6, 40);
    let mut table = Vec::new();
    for rate in [24000u32, 48000] {
        for db in [8.0, 10.0, 12.0, 14.0, 16.0] {
            let mut ok = 0;
            for seed in 0..2 {
                let mut a = Air::new(rate);
                a.snr = Some(db);
                a.seed = 20 + seed;
                a.dc_hz = 300.0;
                a.ppm = 30.0;
                ok += run(&a, &sent).0;
            }
            println!(
                "{rate} Hz, SNR {db:4.1} dB: {ok} of 80 bursts ({:.0}%)",
                ok as f64 / 0.8
            );
            table.push((rate, db, ok));
        }
    }
    let at = |r: u32, d: f64| table.iter().find(|t| t.0 == r && t.1 == d).unwrap().2;
    assert!(at(48000, 16.0) >= 76, "{}", at(48000, 16.0));
    assert!(at(24000, 16.0) >= 72, "{}", at(24000, 16.0));
}
