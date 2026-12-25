//! The subscriber state machine driven against a simulated broker: no
//! socket is ever opened. We check the connect/subscribe handshake, that
//! PUBLISH is delivered only once subscribed, keep-alive pinging, and the
//! ack/ping timeouts with their growing reconnect backoff.

use mqtt::client::{Action, Client, ACK_TIMEOUT_S, BACKOFF_MAX_S, BACKOFF_MIN_S};
use mqtt::packet;

/// A connect-then-subscribe handshake, then one delivered message.
#[test]
fn full_session_and_delivery() {
    let mut c = Client::new("sbx", "pskr/filter/v2/+/+/W1BAW/#", 60, 1);
    let mut out = [0u8; 128];
    let mut now = 1000;

    c.start(now);
    // waiting -> open at once.
    assert_eq!(c.service(now, &mut out), Action::Open);
    c.socket_opened(now);

    // first service sends CONNECT.
    let Action::Send(n) = c.service(now, &mut out) else {
        panic!("expected CONNECT");
    };
    assert_eq!(out[0] >> 4, 1); // CONNECT
    let _ = n;
    assert!(!c.is_ready());

    // broker answers CONNACK accepted.
    let used = c
        .received(now, &packet_bytes(&[0x20, 0x02, 0x00, 0x00]), |_, _| {})
        .unwrap();
    assert_eq!(used, 4);

    // next service sends SUBSCRIBE (packet id 1).
    let Action::Send(n) = c.service(now, &mut out) else {
        panic!("expected SUBSCRIBE");
    };
    assert_eq!(out[0], 0x82);
    assert_eq!(&out[2..4], &[0x00, 0x01]);
    let _ = n;

    // broker answers SUBACK for id 1, QoS 0 granted.
    c.received(now, &[0x90, 0x03, 0x00, 0x01, 0x00], |_, _| {})
        .unwrap();
    assert!(c.is_ready());

    // a PUBLISH is delivered.
    let mut pub_buf = [0u8; 64];
    let pn = packet::publish(
        &mut pub_buf,
        "pskr/filter/v2/20m/FT8/W1BAW/K1ABC",
        b"{}",
        false,
    )
    .unwrap();
    let mut got = None;
    c.received(now, &pub_buf[..pn], |topic, payload| {
        got = Some((topic.to_string(), payload.to_vec()));
    })
    .unwrap();
    assert_eq!(
        got,
        Some((
            "pskr/filter/v2/20m/FT8/W1BAW/K1ABC".to_string(),
            b"{}".to_vec()
        ))
    );

    // after half the keep-alive of quiet, a PINGREQ goes out.
    now += 31;
    let Action::Send(n) = c.service(now, &mut out) else {
        panic!("expected PINGREQ");
    };
    assert_eq!(&out[..n], &[0xC0, 0x00]);
    // PINGRESP clears it; next service just waits.
    c.received(now, &[0xD0, 0x00], |_, _| {}).unwrap();
    assert!(matches!(c.service(now, &mut out), Action::Wait(_)));
}

/// A PUBLISH arriving before SUBACK is not delivered.
#[test]
fn publish_before_subscribed_is_ignored() {
    let mut c = Client::new("sbx", "t/#", 60, 1);
    let mut out = [0u8; 128];
    c.start(0);
    c.service(0, &mut out);
    c.socket_opened(0);
    c.service(0, &mut out); // CONNECT
    let mut pub_buf = [0u8; 32];
    let pn = packet::publish(&mut pub_buf, "t/x", b"hi", false).unwrap();
    let mut delivered = false;
    c.received(0, &pub_buf[..pn], |_, _| delivered = true)
        .unwrap();
    assert!(!delivered);
}

/// A non-zero CONNACK return code closes the connection.
#[test]
fn connack_failure_closes() {
    let mut c = Client::new("sbx", "t/#", 60, 1);
    let mut out = [0u8; 128];
    c.start(0);
    c.service(0, &mut out);
    c.socket_opened(0);
    c.service(0, &mut out); // CONNECT
    c.received(0, &[0x20, 0x02, 0x00, 0x05], |_, _| {}).unwrap(); // code 5
    assert_eq!(c.service(0, &mut out), Action::Close);
}

/// A SUBACK failure byte (0x80) closes the connection.
#[test]
fn suback_failure_closes() {
    let mut c = Client::new("sbx", "t/#", 60, 1);
    let mut out = [0u8; 128];
    c.start(0);
    c.service(0, &mut out);
    c.socket_opened(0);
    c.service(0, &mut out); // CONNECT
    c.received(0, &[0x20, 0x02, 0x00, 0x00], |_, _| {}).unwrap();
    c.service(0, &mut out); // SUBSCRIBE, id 1
    c.received(0, &[0x90, 0x03, 0x00, 0x01, 0x80], |_, _| {})
        .unwrap();
    assert_eq!(c.service(0, &mut out), Action::Close);
}

/// No CONNACK within the timeout closes the connection.
#[test]
fn connack_timeout_closes() {
    let mut c = Client::new("sbx", "t/#", 60, 1);
    let mut out = [0u8; 128];
    c.start(0);
    c.service(0, &mut out);
    c.socket_opened(0);
    c.service(100, &mut out); // CONNECT at t=100, deadline 100+ACK_TIMEOUT
    assert!(matches!(c.service(100, &mut out), Action::Wait(_)));
    assert_eq!(c.service(100 + ACK_TIMEOUT_S, &mut out), Action::Close);
}

/// No PINGRESP after a PINGREQ closes the connection.
#[test]
fn ping_timeout_closes() {
    let mut c = Client::new("sbx", "t/#", 60, 1);
    let mut out = [0u8; 128];
    c.start(0);
    c.service(0, &mut out);
    c.socket_opened(0);
    c.service(0, &mut out); // CONNECT
    c.received(0, &[0x20, 0x02, 0x00, 0x00], |_, _| {}).unwrap();
    c.service(0, &mut out); // SUBSCRIBE
    c.received(0, &[0x90, 0x03, 0x00, 0x01, 0x00], |_, _| {})
        .unwrap();
    // ping at t=30, no response: deadline 30 + 30 = 60.
    assert!(matches!(c.service(30, &mut out), Action::Send(_)));
    assert!(matches!(c.service(45, &mut out), Action::Wait(_)));
    assert_eq!(c.service(60, &mut out), Action::Close);
}

/// Repeated closes make the reconnect backoff grow, and it is capped.
#[test]
fn backoff_grows_and_caps() {
    let mut c = Client::new("sbx", "t/#", 60, 7);
    let mut out = [0u8; 128];
    c.start(0);
    assert_eq!(c.service(0, &mut out), Action::Open);

    let mut now = 0u32;
    let mut last = 0u32;
    for round in 0..12 {
        c.socket_closed(now);
        // While waiting, service tells us to wait.
        let wait = match c.service(now, &mut out) {
            Action::Wait(w) => w,
            Action::Open => 0,
            other => panic!("unexpected {other:?} at round {round}"),
        };
        // The wait is at least the minimum and never far past the cap
        // (cap plus up to half-cap jitter).
        assert!(wait >= BACKOFF_MIN_S || wait == 0, "round {round}: {wait}");
        assert!(wait <= BACKOFF_MAX_S + BACKOFF_MAX_S / 2 + 1);
        // Jump to the retry time: service then says Open.
        now = now.wrapping_add(wait);
        assert_eq!(c.service(now, &mut out), Action::Open, "round {round}");
        last = wait;
    }
    // By the last rounds the backoff has reached the cap region.
    assert!(last >= BACKOFF_MAX_S, "final wait {last}");
}

/// Two whole packets in one buffer are both consumed; a trailing partial
/// packet is left for next time.
#[test]
fn partial_tail_is_kept() {
    let mut c = Client::new("sbx", "t/#", 60, 1);
    let mut out = [0u8; 128];
    c.start(0);
    c.service(0, &mut out);
    c.socket_opened(0);
    c.service(0, &mut out); // CONNECT
    c.received(0, &[0x20, 0x02, 0x00, 0x00], |_, _| {}).unwrap();
    c.service(0, &mut out); // SUBSCRIBE
    c.received(0, &[0x90, 0x03, 0x00, 0x01, 0x00], |_, _| {})
        .unwrap();

    // SUBACK already consumed; now feed PINGRESP + the first 3 bytes of a
    // PUBLISH. Only the PINGRESP is consumed.
    let mut buf = vec![0xD0, 0x00];
    buf.extend_from_slice(&[0x30, 0x07, 0x00]); // partial PUBLISH
    let used = c.received(0, &buf, |_, _| {}).unwrap();
    assert_eq!(used, 2);
}

/// Malformed bytes make `received` return `Err`.
#[test]
fn malformed_stream_errors() {
    let mut c = Client::new("sbx", "t/#", 60, 1);
    // a CONNECT-type packet (type 1) is never sent to a subscriber.
    assert!(c.received(0, &[0x10, 0x00], |_, _| {}).is_err());
}

/// Wrap a fixed payload into a minimal MQTT packet body for the tests that
/// hand raw bytes (identity here; kept for readability).
fn packet_bytes(b: &[u8]) -> Vec<u8> {
    b.to_vec()
}
