//! Feed junk to both parsers: no panic, no endless loop, no spot beyond
//! the caller's buffer. (If a parser looped forever this test would hang,
//! which is the signal we want.)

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
