#![allow(clippy::unwrap_used)]
use ais::msg::{from_armoured, nmea_checksum, to_nmea, Bits, Message};

/// Split a sentence into (payload, fill) after checking its checksum.
fn sentence(s: &str) -> (Vec<u8>, usize) {
    let (body, sum) = s.trim_start_matches('!').split_once('*').unwrap();
    assert_eq!(
        nmea_checksum(body.as_bytes()),
        u8::from_str_radix(sum, 16).unwrap(),
        "{s}"
    );
    let f: Vec<&str> = body.split(',').collect();
    (f[5].as_bytes().to_vec(), f[6].parse().unwrap())
}

fn bytes(sentences: &[&str]) -> Vec<u8> {
    let mut payload = Vec::new();
    let mut fill = 0;
    for s in sentences {
        let (p, f) = sentence(s);
        payload.extend(p);
        fill = f;
    }
    let mut out = vec![0u8; 200];
    let n = from_armoured(&payload, fill, &mut out).unwrap();
    out.truncate(n);
    out
}

// Published example sentences (checksums checked above, so the strings
// are as published); the expected values were noted before this decoder
// was run on them. Source: see docs/PROVENANCE.md.
#[test]
fn published_type_1() {
    let b = bytes(&["!AIVDM,1,1,,B,177KQJ5000G?tO`K>RA1wUbN0TKH,0*5C"]);
    let m = Message::decode(&b).unwrap();
    assert_eq!(m.msg_type, 1);
    assert_eq!(m.mmsi, 477553000);
    assert_eq!(m.status, 5); // moored
    assert_eq!(m.sog, 0);
    assert!(m.has_pos);
    // -122.345832 and 47.582833 degrees, in 1/10000 minute.
    assert!((m.lon - (-73_407_499)).abs() <= 2, "lon {}", m.lon);
    assert!((m.lat - 28_549_700).abs() <= 2, "lat {}", m.lat);
    assert_eq!(m.cog, 510);
    assert_eq!(m.heading, 181);
    assert_eq!(m.second, 15);
}

#[test]
fn published_type_5_two_sentences() {
    let b = bytes(&[
        "!AIVDM,2,1,1,A,55?MbV02;H;s<HtKR20EHE:0@T4@Dn2222222216L961O5Gf0NSQEp6ClRp8,0*1C",
        "!AIVDM,2,2,1,A,88888888880,2*25",
    ]);
    assert_eq!(b.len(), 53);
    let m = Message::decode(&b).unwrap();
    assert_eq!(m.msg_type, 5);
    assert_eq!(m.mmsi, 351759000);
    assert_eq!(m.imo, 9134270);
    assert_eq!(m.callsign.as_str(), "3FOF8");
    assert_eq!(m.name.as_str(), "EVER DIADEM");
    assert_eq!(m.ship_type, 70);
    assert_eq!(
        (m.to_bow, m.to_stern, m.to_port, m.to_starboard),
        (225, 70, 1, 31)
    );
    assert_eq!(
        (m.eta_month, m.eta_day, m.eta_hour, m.eta_minute),
        (5, 15, 14, 0)
    );
    assert_eq!(m.draught, 122);
    assert_eq!(m.destination.as_str(), "NEW YORK");
}

#[test]
fn nmea_round_trip_and_split() {
    let one = "!AIVDM,1,1,,B,177KQJ5000G?tO`K>RA1wUbN0TKH,0*5C\r\n";
    let b = bytes(&[one.trim_end()]);
    let mut out = [0u8; 200];
    let n = to_nmea(&b, b'B', 0, &mut out).unwrap();
    assert_eq!(std::str::from_utf8(&out[..n]).unwrap(), one);
    // Type 5 needs two sentences; written and read back the same.
    let five = bytes(&[
        "!AIVDM,2,1,1,A,55?MbV02;H;s<HtKR20EHE:0@T4@Dn2222222216L961O5Gf0NSQEp6ClRp8,0*1C",
        "!AIVDM,2,2,1,A,88888888880,2*25",
    ]);
    let n = to_nmea(&five, b'A', 1, &mut out).unwrap();
    let text = std::str::from_utf8(&out[..n]).unwrap();
    let lines: Vec<&str> = text.split("\r\n").filter(|l| !l.is_empty()).collect();
    assert_eq!(lines.len(), 2);
    assert!(lines.iter().all(|l| l.len() <= 82));
    assert_eq!(bytes(&lines), five);
    // Too small a buffer: refused, not cut.
    assert!(to_nmea(&five, b'A', 1, &mut out[..50]).is_none());
}

#[test]
fn bit_fields() {
    let b = [0b1011_0000, 0xFF, 0x00, 0x80];
    let r = Bits::new(&b);
    assert_eq!(r.u(0, 4), Some(0b1011));
    assert_eq!(r.i(0, 4), Some(-5));
    assert_eq!(r.u(4, 8), Some(0x0F));
    assert_eq!(r.i(8, 8), Some(-1));
    assert_eq!(r.u(24, 1), Some(1));
    assert_eq!(r.u(25, 8), None);
    assert_eq!(r.u(0, 33), None);
}

#[test]
fn short_messages_are_refused_not_misread() {
    let b = bytes(&["!AIVDM,1,1,,B,177KQJ5000G?tO`K>RA1wUbN0TKH,0*5C"]);
    for n in 0..b.len() {
        let m = Message::decode(&b[..n]);
        if n < 18 {
            assert!(m.is_none(), "{n} bytes");
        }
    }
    assert!(Message::decode(&b).is_some());
}
