//! Read PSKReporter's MQTT "who heard me" spots.
//!
//! PSKReporter's author recommends subscribing to the broker
//! `mqtt.pskreporter.info` and taking all reports of our own call, rather
//! than polling the retrieve interface. The broker publishes one spot per
//! MQTT message: the topic places the spot in a tree, and the payload is a
//! one-line JSON object with the fields.
//!
//! Topic (prefix `pskr/filter/v2` for complete, valid spots):
//! `pskr/filter/v2/<band>/<mode>/<sender>/<receiver>/<sender grid>/<receiver grid>/<sender country>/<receiver country>`.
//! A `/` in a callsign becomes `.` in the topic. To hear every report of
//! our call we put it at the sender level and wildcard the rest:
//! [`subscribe_topic`] builds `pskr/filter/v2/+/+/<CALL>/#`.
//!
//! Payload fields (the ones we use): `sc` sender call (us), `sl` sender
//! grid, `rc` receiver call (who heard us), `rl` receiver grid, `f`
//! frequency Hz, `rp` signal report (SNR) dB, `t` the receiver's report
//! time (Unix seconds), `t_tx` the transmission start time when known
//! (preferred over `t`), `b` band, `md` mode. The spot placed on the map
//! is the **receiver** (`rc`/`rl`), the station that heard us, matching
//! the retrieve-interface parser in [`crate::psk`].
//!
//! Nothing here connects: [`crate::mqtt`] (the firmware's MQTT client)
//! hands each PUBLISH's topic and payload to [`parse`]. Source and format,
//! read as data from <https://mqtt.pskreporter.info/>, are in
//! `docs/cloud/psk-snr-mqtt.md` and `docs/PROVENANCE.md`.

use crate::callsign::MAX_CALL;
use crate::jsonrow::{self, parse_i64, parse_u64};
use crate::spot::{Collector, Raw, Source};

/// The topic prefix of complete, valid spots.
pub const TOPIC_PREFIX: &[u8] = b"pskr/filter/v2";

/// Build the subscribe topic that takes every report of `call`:
/// `pskr/filter/v2/+/+/<CALL>/#`. `call` is upper-cased and checked (a
/// plain callsign only); any `/` in it becomes `.`. Returns the length
/// written, or `None` if `call` is not a callsign or `out` is too small.
pub fn subscribe_topic(call: &[u8], out: &mut [u8]) -> Option<usize> {
    let mut norm = [0u8; MAX_CALL];
    let n = crate::callsign::normalize(call, &mut norm)?;
    const HEAD: &[u8] = b"pskr/filter/v2/+/+/";
    const TAIL: &[u8] = b"/#";
    let total = HEAD.len() + n + TAIL.len();
    if out.len() < total {
        return None;
    }
    let mut p = 0;
    for &c in HEAD {
        *out.get_mut(p)? = c;
        p += 1;
    }
    for &c in norm.get(..n)? {
        *out.get_mut(p)? = if c == b'/' { b'.' } else { c };
        p += 1;
    }
    for &c in TAIL {
        *out.get_mut(p)? = c;
        p += 1;
    }
    Some(p)
}

/// Parse one MQTT spot (its `topic` and JSON `payload`) and place the
/// receiving station on the map through `c`. Returns `true` if the message
/// was a PSKReporter v2 spot with a well-formed flat-JSON payload (whether
/// or not the spot survived the collector's grid/age checks); `false` for
/// a topic that is not `pskr/filter/v2/...` or a payload that is not a flat
/// JSON object.
pub fn parse(topic: &[u8], payload: &[u8], c: &mut Collector<'_>) -> bool {
    if !topic_is_v2(topic) {
        return false;
    }
    let mut call: &[u8] = &[];
    let mut grid: &[u8] = &[];
    let mut freq: u64 = 0;
    let mut t: Option<i64> = None;
    let mut t_tx: Option<i64> = None;
    let mut snr: Option<i16> = None;

    let ok = jsonrow::object(payload, |key, value, _is_str| match key {
        b"rc" => call = value,
        b"rl" => grid = value,
        b"f" => freq = parse_u64(value).unwrap_or(0),
        b"t" => t = parse_i64(value),
        b"t_tx" => t_tx = parse_i64(value),
        b"rp" => snr = parse_i64(value).and_then(|v| i16::try_from(v).ok()),
        _ => {}
    });
    if !ok {
        return false;
    }

    c.add(Raw {
        call,
        grid,
        freq_hz: freq,
        time_utc: t_tx.or(t),
        snr_db: snr,
        band: 0,
        source: Source::PskReporter,
    });
    true
}

/// True if `topic` begins with `pskr/filter/v2` followed by the end or a
/// `/` (so `v2raw` is not mistaken for `v2`).
fn topic_is_v2(topic: &[u8]) -> bool {
    let Some(head) = topic.get(..TOPIC_PREFIX.len()) else {
        return false;
    };
    if head != TOPIC_PREFIX {
        return false;
    }
    matches!(topic.get(TOPIC_PREFIX.len()), None | Some(b'/'))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::spot::Spot;

    #[test]
    fn builds_subscribe_topic() {
        let mut out = [0u8; 64];
        let n = subscribe_topic(b"w1baw", &mut out).unwrap();
        assert_eq!(&out[..n], b"pskr/filter/v2/+/+/W1BAW/#");
        // a slash in the call becomes a dot.
        let n = subscribe_topic(b"W1BAW/P", &mut out).unwrap();
        assert_eq!(&out[..n], b"pskr/filter/v2/+/+/W1BAW.P/#");
    }

    #[test]
    fn rejects_bad_call_or_tiny_buffer() {
        let mut out = [0u8; 64];
        assert!(subscribe_topic(b"<not a call>", &mut out).is_none());
        let mut tiny = [0u8; 8];
        assert!(subscribe_topic(b"W1BAW", &mut tiny).is_none());
    }

    // A made-up spot message in the broker's exact shape (the page's own
    // sample has real calls PP2CS/N9EAT; here W1BAW is our own call and
    // K1ABC is invented, grids invented). t_tx present and preferred.
    const TOPIC: &[u8] = b"pskr/filter/v2/20m/FT8/W1BAW/K1ABC/FN42/FN31/291/291";
    const PAYLOAD: &[u8] = br#"{"sq":12345678,"f":14075528,"md":"FT8","rp":-7,"t":1766412100,"t_tx":1766412000,"sc":"W1BAW","sl":"FN42","rc":"K1ABC","rl":"FN31","sa":291,"ra":291,"b":"20m"}"#;

    #[test]
    fn reads_a_spot() {
        let mut buf = [Spot::blank(); 8];
        let mut c = Collector::new(&mut buf, 41_000_000, -72_000_000, 1_766_412_500, 0);
        assert!(parse(TOPIC, PAYLOAD, &mut c));
        assert_eq!(c.len(), 1);
        assert_eq!(buf[0].call(), b"K1ABC"); // the receiver, who heard us
        assert_eq!(buf[0].grid(), b"FN31");
        assert_eq!(buf[0].freq_hz, 14_075_528);
        assert_eq!(buf[0].snr_db, -7);
        assert_eq!(buf[0].has_snr, 1);
        assert_eq!(buf[0].time_utc, 1_766_412_000); // t_tx, not t
        assert_eq!(buf[0].source, Source::PskReporter as u8);
        assert!(buf[0].dist_m > 0);
    }

    #[test]
    fn falls_back_to_t_without_t_tx() {
        let payload = br#"{"f":7074000,"rp":3,"t":1766410000,"rc":"K2DEF","rl":"EM10"}"#;
        let mut buf = [Spot::blank(); 4];
        let mut c = Collector::new(&mut buf, 41_000_000, -72_000_000, 1_766_412_500, 0);
        assert!(parse(TOPIC, payload, &mut c));
        assert_eq!(c.len(), 1);
        assert_eq!(buf[0].time_utc, 1_766_410_000);
        assert_eq!(buf[0].has_time, 1);
    }

    #[test]
    fn rejects_wrong_topic_and_bad_payload() {
        let mut buf = [Spot::blank(); 4];
        let mut c = Collector::new(&mut buf, 0, 0, 0, 0);
        // not a v2 topic
        assert!(!parse(
            b"pskr/filter/v2raw/20m/FT8/W1BAW/K1ABC",
            PAYLOAD,
            &mut c
        ));
        assert!(!parse(b"something/else", PAYLOAD, &mut c));
        // v2 prefix exactly (no trailing slash) is accepted as a prefix
        assert!(parse(b"pskr/filter/v2", PAYLOAD, &mut c));
        // payload not a flat JSON object
        let mut c2 = Collector::new(&mut buf, 0, 0, 0, 0);
        assert!(!parse(TOPIC, b"not json", &mut c2));
        assert!(!parse(TOPIC, br#"{"rl":{"nested":1}}"#, &mut c2));
    }

    #[test]
    fn spot_with_no_grid_is_counted_but_not_placed() {
        let payload = br#"{"f":14074000,"rp":1,"t_tx":1766412000,"rc":"K9NOGRID"}"#;
        let mut buf = [Spot::blank(); 4];
        let mut c = Collector::new(&mut buf, 0, 0, 1_766_412_500, 0);
        assert!(parse(TOPIC, payload, &mut c)); // well-formed JSON
        assert_eq!(c.len(), 0); // but no grid, so not on the map
        assert_eq!(c.dropped_grid(), 1);
    }
}
