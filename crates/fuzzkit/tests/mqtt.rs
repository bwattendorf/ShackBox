//! MQTT 3.1.1 control packets (crates/mqtt: the PSKReporter subscriber's
//! protocol) and the "who heard me" spot parsers (crates/heardmap: the
//! broker's MQTT topic+payload, PSKReporter's XML, wspr.live's JSON). Junk,
//! truncated and bit-flipped input must never panic, hang or read out of
//! bounds, and nothing a parser places may run past the caller's buffer.
//! Seeded mutation with a replayable seed; made-up calls and grids only.
#![allow(clippy::unwrap_used, dead_code)]

use heardmap::spot::{Collector, Spot};
use std::hint::black_box;

// ---- MQTT control packets ----

/// Valid outgoing and incoming packets, as seeds the mutator chews on.
fn mqtt_seeds() -> Vec<Vec<u8>> {
    let mut seeds: Vec<Vec<u8>> = Vec::new();
    let mut buf = [0u8; 300];
    // Outgoing packets from the encoders.
    if let Ok(n) = mqtt::packet::connect(&mut buf, "ShackBox-W1BAW", 60) {
        seeds.push(buf[..n].to_vec());
    }
    if let Ok(n) = mqtt::packet::subscribe(&mut buf, 1, "pskr/filter/v2/+/+/W1BAW/#") {
        seeds.push(buf[..n].to_vec());
    }
    if let Ok(n) = mqtt::packet::unsubscribe(&mut buf, 2, "pskr/filter/v2/+/+/W1BAW/#") {
        seeds.push(buf[..n].to_vec());
    }
    if let Ok(n) = mqtt::packet::publish(&mut buf, "a/b", b"hello", false) {
        seeds.push(buf[..n].to_vec());
    }
    if let Ok(n) = mqtt::packet::pingreq(&mut buf) {
        seeds.push(buf[..n].to_vec());
    }
    if let Ok(n) = mqtt::packet::disconnect(&mut buf) {
        seeds.push(buf[..n].to_vec());
    }
    // Incoming packets, by hand (the broker's side; decode() reads these).
    seeds.push(vec![0x20, 0x02, 0x00, 0x00]); // CONNACK accepted
    seeds.push(vec![0x20, 0x02, 0x01, 0x05]); // CONNACK session-present, bad code
    seeds.push(vec![0x90, 0x03, 0x00, 0x01, 0x00]); // SUBACK ok
    seeds.push(vec![0x90, 0x03, 0x00, 0x01, 0x80]); // SUBACK failure
    seeds.push(vec![0xB0, 0x02, 0x00, 0x02]); // UNSUBACK
    seeds.push(vec![0xD0, 0x00]); // PINGRESP
                                  // PUBLISH: topic then payload (a made-up spot line).
    let topic = b"pskr/filter/v2/20m/FT8/W1BAW/K1ABC";
    let payload = br#"{"rc":"K1ABC","rl":"FN42","t":1766412100,"f":14075528}"#;
    let mut pub_body = Vec::new();
    pub_body.extend_from_slice(&(topic.len() as u16).to_be_bytes());
    pub_body.extend_from_slice(topic);
    pub_body.extend_from_slice(payload);
    let mut p = vec![0x30u8];
    // remaining length (single byte, the body is under 127)
    p.push(pub_body.len() as u8);
    p.extend_from_slice(&pub_body);
    seeds.push(p);
    // Two packets back to back, so the stream decoder is driven past one.
    let mut two = seeds[seeds.len() - 1].clone();
    two.extend_from_slice(&[0xD0, 0x00]);
    seeds.push(two);
    seeds
}

#[test]
fn mqtt_packet_decode() {
    let seeds = mqtt_seeds();
    let refs: Vec<&[u8]> = seeds.iter().map(|v| v.as_slice()).collect();
    fuzzkit::bytes("mqtt_decode", 300_000, &refs, 4000, |b| {
        // Decode every whole packet at the front, dropping each in turn.
        let mut at = 0usize;
        let mut guard = 0u32;
        loop {
            let rest = b.get(at..).unwrap_or(&[]);
            match mqtt::packet::decode(rest) {
                Ok(Some((pkt, n))) => {
                    // A reported packet must consume at least one byte, or
                    // this loop could spin forever on a buggy decoder.
                    assert!(n >= 1, "decode consumed zero bytes");
                    assert!(at + n <= b.len(), "decode ran past the buffer");
                    match pkt {
                        mqtt::packet::Incoming::Publish { topic, payload, .. } => {
                            // topic is &str within the buffer; reading it is safe
                            let _ = black_box((topic.len(), payload.len()));
                        }
                        other => {
                            let _ = black_box(other);
                        }
                    }
                    at += n;
                    guard += 1;
                    if guard > 100_000 {
                        break;
                    }
                }
                Ok(None) => break,
                Err(e) => {
                    let _ = black_box(e);
                    break;
                }
            }
        }
    });
}

#[test]
fn mqtt_client_on_random_stream() {
    let seeds = mqtt_seeds();
    fuzzkit::run(
        fuzzkit::Config::new("mqtt_client", 60_000),
        {
            let seeds: Vec<Vec<u8>> = seeds;
            move |rng: &mut fuzzkit::Rng| {
                (0..rng.range(1, 20))
                    .map(|_| fuzzkit::gen_bytes(rng, &seeds, 500))
                    .collect::<Vec<_>>()
            }
        },
        |chunks: &Vec<Vec<u8>>, rng| {
            let mut cl = mqtt::client::Client::new(
                "ShackBox-W1BAW",
                "pskr/filter/v2/+/+/W1BAW/#",
                60,
                rng.u32(),
            );
            let mut now = 0u32;
            cl.start(now);
            let mut out = [0u8; 512];
            // Drive the state machine; feed each chunk; never let a bad
            // stream panic or loop (a hang would trip the harness timer).
            for c in chunks {
                now = now.wrapping_add(rng.below(300) as u32);
                for _ in 0..8 {
                    match cl.service(now, &mut out) {
                        mqtt::client::Action::Open => cl.socket_opened(now),
                        mqtt::client::Action::Send(n) => {
                            assert!(n <= out.len());
                        }
                        mqtt::client::Action::Close => cl.socket_closed(now),
                        mqtt::client::Action::Wait(_) => break,
                    }
                }
                let mut count = 0u32;
                let r = cl.received(now, c, |topic, payload| {
                    count = count.saturating_add(1);
                    let _ = black_box((topic.len(), payload.len()));
                });
                let _ = black_box((r, count, cl.is_ready(), cl.is_connected()));
            }
        },
        |chunks: &Vec<Vec<u8>>| {
            chunks
                .iter()
                .map(|f| fuzzkit::show_bytes(f))
                .collect::<Vec<_>>()
                .join("\n")
        },
    );
}

#[test]
fn mqtt_encoders_on_fuzzed_fields() {
    // The encoders take caller text and payloads; a long or odd string or
    // a tiny buffer must give an error, never a panic or an overrun.
    fuzzkit::text(
        "mqtt_encode",
        200_000,
        &["ShackBox-W1BAW", "pskr/filter/v2/+/+/W1BAW/#", "a/b/c", ""],
        400,
        |s| {
            for cap in [0usize, 1, 4, 16, 300] {
                let mut buf = vec![0u8; cap];
                let _ = black_box(mqtt::packet::connect(&mut buf, s, 60));
                let _ = black_box(mqtt::packet::subscribe(&mut buf, 1, s));
                let _ = black_box(mqtt::packet::unsubscribe(&mut buf, 2, s));
                if let Ok(n) = mqtt::packet::publish(&mut buf, s, s.as_bytes(), true) {
                    assert!(n <= cap);
                }
            }
        },
    );
}

// ---- heardmap: the "who heard me" spot parsers ----

fn collector<'a>(buf: &'a mut [Spot]) -> Collector<'a> {
    Collector::new(buf, 42_000_000, -72_000_000, 1_766_413_000, 3600)
}

#[test]
fn heardmap_mqtt_spot() {
    // A valid topic and a made-up flat-JSON payload in the broker's shape.
    let topics: Vec<&[u8]> = vec![
        b"pskr/filter/v2/20m/FT8/W1BAW/K1ABC",
        b"pskr/filter/v2/+/+/W1BAW/#",
        b"pskr/filter/v2/40m/FT4/W1BAW/DL1XYZ",
    ];
    let payloads: Vec<&[u8]> = vec![
        br#"{"sq":12345678,"f":14075528,"md":"FT8","rp":-7,"t":1766412100,"t_tx":1766412000,"sc":"W1BAW","sl":"FN42","rc":"K1ABC","rl":"FN31","sa":108,"ra":291,"b":"20m"}"#,
        br#"{"rc":"K1ABC","rl":"FN42","t":1,"f":1,"rp":0}"#,
        b"{}",
    ];
    // Fuzz the payload under valid topics, and the topic under a valid
    // payload: either side may be junk.
    let mut seeds: Vec<&[u8]> = Vec::new();
    seeds.extend_from_slice(&topics);
    seeds.extend_from_slice(&payloads);
    fuzzkit::run(
        fuzzkit::Config::new("heardmap_mqtt", 300_000),
        {
            let seeds: Vec<Vec<u8>> = seeds.iter().map(|s| s.to_vec()).collect();
            move |rng: &mut fuzzkit::Rng| {
                let a = fuzzkit::gen_bytes(rng, &seeds, 600);
                let b = fuzzkit::gen_bytes(rng, &seeds, 600);
                (a, b)
            }
        },
        |pair: &(Vec<u8>, Vec<u8>), _| {
            let mut buf = [Spot::blank(); 8];
            let mut c = collector(&mut buf);
            let _ = black_box(heardmap::mqtt::parse(&pair.0, &pair.1, &mut c));
            assert!(c.len() <= 8, "collector placed more than the buffer holds");
            // Subscribe-topic builder on the same bytes: never overrun its
            // own output, whatever buffer size it is handed.
            for cap in [0usize, 1, 20, 48, 80] {
                let mut t = vec![0u8; cap];
                if let Some(n) = heardmap::mqtt::subscribe_topic(&pair.0, &mut t) {
                    assert!(n <= cap);
                }
            }
        },
        |pair: &(Vec<u8>, Vec<u8>)| {
            format!(
                "topic: {}\npayload: {}",
                fuzzkit::show_bytes(&pair.0),
                fuzzkit::show_bytes(&pair.1)
            )
        },
    );
}

#[test]
fn heardmap_psk_and_wspr_and_rows() {
    let seeds: Vec<&[u8]> = vec![
        br#"<receptionReports><receptionReport receiverCallsign="K1ABC" receiverLocator="FN42" senderCallsign="W1BAW" frequency="14074000" flowStartSeconds="1766412000" mode="FT8" sNR="-3"/></receptionReports>"#,
        br#"{"t":1766412000,"rx_sign":"K1ABC","rx_loc":"FN42","snr":-12,"band":14,"frequency":14097100}
{"t":1766412120,"rx_sign":"DL1XYZ","rx_loc":"JO31","snr":-18,"band":14,"frequency":14097102}
"#,
        br#"{"a":-1,"b":99999999999999999999,"c":"x"}"#,
    ];
    fuzzkit::bytes("heardmap_rows", 200_000, &seeds, 4000, |b| {
        // parse() returns the number of object-shaped lines seen, which is
        // not bounded; the invariant is that nothing is placed past the
        // caller's 8-slot buffer (Collector::len).
        let mut buf = [Spot::blank(); 8];
        {
            let mut c = collector(&mut buf);
            let _ = black_box(heardmap::psk::parse(b, &mut c));
            assert!(c.len() <= 8, "psk collector overran the buffer");
        }
        let mut buf2 = [Spot::blank(); 8];
        {
            let mut c = collector(&mut buf2);
            let _ = black_box(heardmap::wspr::parse(b, &mut c));
            assert!(c.len() <= 8, "wspr collector overran the buffer");
        }
        // Reading the accessors on whatever was placed must not panic.
        for s in buf.iter().chain(buf2.iter()) {
            let _ = black_box((s.call(), s.grid()));
        }
        // The flat-JSON row scanner, and the two number parsers, on each
        // line of the input.
        for line in b.split(|&c| c == b'\n') {
            let _ = black_box(heardmap::jsonrow::object(line, |k, v, s| {
                let _ = black_box((k.len(), v.len(), s));
            }));
            let _ = black_box(heardmap::jsonrow::parse_i64(line));
            let _ = black_box(heardmap::jsonrow::parse_u64(line));
        }
    });
}
