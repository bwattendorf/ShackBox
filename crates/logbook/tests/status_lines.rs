//! Status lines: write, read back, every service and state, and the seal.

use logbook::status::{Service, StatusLine, UpState};

fn line(id: u32, rev: u16, service: Service, state: UpState, day: u32) -> StatusLine {
    StatusLine {
        id,
        rev,
        service,
        state,
        yyyymmdd: day,
    }
}

#[test]
fn every_service_and_state_round_trips() {
    let services = [
        Service::Lotw,
        Service::Qrz,
        Service::Clublog,
        Service::Eqsl,
        Service::Hamqth,
        Service::Wavelog,
    ];
    let states = [
        UpState::Waiting,
        UpState::Sent,
        UpState::Done,
        UpState::Refused,
        UpState::Held,
        UpState::Confirmed,
    ];
    let mut buf = [0u8; 64];
    for (si, &svc) in services.iter().enumerate() {
        for (ti, &st) in states.iter().enumerate() {
            let l = line(
                1000 + si as u32 * 10 + ti as u32,
                ti as u16,
                svc,
                st,
                20261225,
            );
            let n = l.write(&mut buf).expect("fits");
            // The line ends in CR LF.
            assert_eq!(&buf[n - 2..n], b"\r\n");
            assert_eq!(StatusLine::parse(&buf[..n]), Some(l), "{svc:?}/{st:?}");
            // Parsing without the CR LF works too.
            assert_eq!(StatusLine::parse(&buf[..n - 2]), Some(l));
        }
    }
}

#[test]
fn a_known_line_reads_as_expected() {
    let want = line(42, 1, Service::Lotw, UpState::Done, 20261225);
    let mut buf = [0u8; 64];
    let n = want.write(&mut buf).unwrap();
    let text = core::str::from_utf8(&buf[..n]).unwrap();
    assert!(
        text.starts_with("S|42|1|LOTW|DONE|20261225*"),
        "got {text:?}"
    );
    assert_eq!(StatusLine::parse(&buf[..n]), Some(want));
}

#[test]
fn a_bad_seal_is_refused() {
    let good = line(7, 0, Service::Qrz, UpState::Sent, 20261201);
    let mut buf = [0u8; 64];
    let n = good.write(&mut buf).unwrap();
    assert_eq!(StatusLine::parse(&buf[..n]), Some(good));
    // Flip a body byte: the seal no longer matches.
    let mut bad = buf[..n].to_vec();
    bad[3] ^= 1;
    assert_eq!(StatusLine::parse(&bad), None);
    // Corrupt a seal digit (second hex, at n-1, before CR LF... the line
    // here has no CR LF stripped yet; the hex is at n-4 and n-3? write adds
    // CR LF, so the hex digits are at n-4 and n-3). Flip one.
    let mut bad2 = buf[..n].to_vec();
    bad2[n - 3] = if bad2[n - 3] == b'0' { b'1' } else { b'0' };
    assert_eq!(StatusLine::parse(&bad2), None);
}

#[test]
fn junk_and_wrong_shape_are_refused() {
    assert_eq!(StatusLine::parse(b""), None);
    assert_eq!(StatusLine::parse(b"garbage"), None);
    assert_eq!(StatusLine::parse(b"S|1|0|NOSUCH|DONE|20261225*"), None); // service
    assert_eq!(StatusLine::parse(b"S|1|0|LOTW|NOPE|20261225*"), None); // state
    assert_eq!(StatusLine::parse(b"X|1|0|LOTW|DONE|20261225*00"), None); // not S
    assert_eq!(StatusLine::parse(b"S|1|0|LOTW|DONE*00"), None); // too few fields
                                                                // An extra field is refused even with a correct seal: build one.
    let body = b"S|1|0|LOTW|DONE|20261225|extra";
    let mut x = 0u8;
    for &b in body {
        x ^= b;
    }
    let mut v = body.to_vec();
    v.push(b'*');
    let hx = |n: u8| if n < 10 { b'0' + n } else { b'A' + n - 10 };
    v.push(hx(x >> 4));
    v.push(hx(x & 0xF));
    assert_eq!(StatusLine::parse(&v), None);
}

#[test]
fn a_zero_day_is_allowed() {
    let l = line(5, 2, Service::Eqsl, UpState::Waiting, 0);
    let mut buf = [0u8; 64];
    let n = l.write(&mut buf).unwrap();
    assert_eq!(StatusLine::parse(&buf[..n]), Some(l));
}
