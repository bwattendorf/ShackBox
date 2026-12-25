//! Feed junk to both parsers: no panic, no endless loop, no spot beyond
//! the caller's buffer. (If a parser looped forever this test would hang,
//! which is the signal we want.)

use heardmap::mqtt;
use heardmap::psk;
use heardmap::spot::{Collector, Spot};
use heardmap::wspr;

/// A tiny deterministic PRNG so the fuzz is repeatable.
struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        // xorshift64*
        let mut x = self.0;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        self.0 = x;
        x.wrapping_mul(0x2545_F491_4F6C_DD1D)
    }
    fn byte(&mut self) -> u8 {
        (self.next() & 0xFF) as u8
    }
}

fn run_both(body: &[u8]) {
    let mut buf = [Spot::blank(); 8];
    let n = {
        let mut c = Collector::new(&mut buf, 42_000_000, -72_000_000, 1_766_413_000, 3600);
        let _ = wspr::parse(body, &mut c);
        assert!(c.len() <= 8);
        c.len()
    };
    for s in buf.iter().take(n) {
        // Reading the accessors must not panic.
        let _ = s.call();
        let _ = s.grid();
    }
    let mut buf2 = [Spot::blank(); 8];
    let mut c2 = Collector::new(&mut buf2, 0, 0, 1_766_413_000, 0);
    let _ = psk::parse(body, &mut c2);
    assert!(c2.len() <= 8);

    // The MQTT spot parser: the body as a payload under a valid topic, and
    // the body as a topic under a valid payload. Neither may panic, loop or
    // overrun the buffer; subscribe_topic never overruns its own.
    let mut buf3 = [Spot::blank(); 8];
    let mut c3 = Collector::new(&mut buf3, 42_000_000, -72_000_000, 1_766_413_000, 0);
    let _ = mqtt::parse(b"pskr/filter/v2/20m/FT8/W1BAW/K1ABC", body, &mut c3);
    let _ = mqtt::parse(
        body,
        br#"{"rc":"K1ABC","rl":"FN42","t":1,"f":1,"rp":0}"#,
        &mut c3,
    );
    assert!(c3.len() <= 8);
    let mut topic = [0u8; 48];
    let _ = mqtt::subscribe_topic(body, &mut topic);
}

#[test]
fn random_bytes() {
    let mut rng = Rng(0x1234_5678_9ABC_DEF0);
    let mut body = Vec::new();
    for _ in 0..20_000 {
        let len = (rng.next() % 512) as usize;
        body.clear();
        for _ in 0..len {
            body.push(rng.byte());
        }
        run_both(&body);
    }
}

#[test]
fn random_from_a_structured_alphabet() {
    // Bytes drawn from characters that actually appear in the two formats,
    // to hit the parsers' branches more often.
    let alpha = b"{}[]\":,-. \t\r\n0123456789abcdefABCDEFGHIJKLMNOPQRSTUVWXYZ<>/=receptionReportLocatorCallsignfrequencyflowStartSecondssNRrx_signrx_locbandt";
    let mut rng = Rng(0xDEAD_BEEF_CAFE_0001);
    let mut body = Vec::new();
    for _ in 0..20_000 {
        let len = (rng.next() % 400) as usize;
        body.clear();
        for _ in 0..len {
            let idx = (rng.next() as usize) % alpha.len();
            body.push(alpha[idx]);
        }
        run_both(&body);
    }
}

#[test]
fn flip_and_truncate_the_wspr_sample() {
    let sample = br#"{"t":1766412000,"rx_sign":"K1ABC","rx_loc":"FN42","snr":-12,"band":14,"frequency":14097100}
{"t":1766412120,"rx_sign":"DL1XYZ","rx_loc":"JO31","snr":-18,"band":14,"frequency":14097102}
"#;
    // Every single-byte value change.
    for i in 0..sample.len() {
        for delta in [1u8, 7, 64, 128, 255] {
            let mut v = sample.to_vec();
            v[i] = v[i].wrapping_add(delta);
            run_both(&v);
        }
    }
    // Every truncation.
    for i in 0..=sample.len() {
        run_both(&sample[..i]);
    }
}

#[test]
fn flip_and_truncate_the_mqtt_payload() {
    // A made-up spot payload in the broker's shape (W1BAW our own call,
    // K1ABC invented, grids invented).
    let sample = br#"{"sq":12345678,"f":14075528,"md":"FT8","rp":-7,"t":1766412100,"t_tx":1766412000,"sc":"W1BAW","sl":"FN42","rc":"K1ABC","rl":"FN31","sa":108,"ra":291,"b":"20m"}"#;
    for i in 0..sample.len() {
        for delta in [1u8, 7, 64, 128, 255] {
            let mut v = sample.to_vec();
            v[i] = v[i].wrapping_add(delta);
            let mut buf = [Spot::blank(); 8];
            let mut c = Collector::new(&mut buf, 42_000_000, -72_000_000, 1_766_413_000, 0);
            let _ = mqtt::parse(b"pskr/filter/v2/20m/FT8/W1BAW/K1ABC", &v, &mut c);
            assert!(c.len() <= 8);
        }
    }
    for i in 0..=sample.len() {
        let mut buf = [Spot::blank(); 8];
        let mut c = Collector::new(&mut buf, 42_000_000, -72_000_000, 1_766_413_000, 0);
        let _ = mqtt::parse(b"pskr/filter/v2/20m/FT8/W1BAW/K1ABC", &sample[..i], &mut c);
        assert!(c.len() <= 8);
    }
}

#[test]
fn flip_and_truncate_the_psk_sample() {
    let sample = br#"<receptionReports><receptionReport receiverCallsign="K1ABC" receiverLocator="FN42" senderCallsign="W1BAW" frequency="14074000" flowStartSeconds="1766412000" mode="FT8" sNR="-3"/></receptionReports>"#;
    for i in 0..sample.len() {
        for delta in [1u8, 7, 64, 128, 255] {
            let mut v = sample.to_vec();
            v[i] = v[i].wrapping_add(delta);
            run_both(&v);
        }
    }
    for i in 0..=sample.len() {
        run_both(&sample[..i]);
    }
}
