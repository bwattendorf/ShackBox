//! APRS message fields: parse and build. Examples marked "spec" are the
//! APRS 1.0.1 examples (chapter 13 telemetry, chapter 14 messages), with
//! the spec's shown-space marks written as spaces; calls in our own
//! examples are made up.
mod common;
use aprs::msg::{
    build_ack, build_announcement, build_bulletin, build_message, parse, BuildError, Id, Kind,
    Message, Reply, Telemetry, INFO_MAX,
};
use common::Rng;

fn id(s: &str) -> Id {
    Id::new(s.as_bytes()).unwrap()
}

fn p(s: &str) -> Message<'_> {
    parse(s.as_bytes()).unwrap_or_else(|| panic!("no parse: {s}"))
}

#[test]
fn spec_message_with_number() {
    // Spec ch. 14, message with a message identifier.
    let m = p(":WU2Z     :Testing{003");
    assert_eq!(m.addressee, b"WU2Z");
    assert_eq!(
        m.kind,
        Kind::Message {
            text: b"Testing",
            id: Some(id("003")),
            reply: Reply::None
        }
    );
}

#[test]
fn spec_message_without_number() {
    let m = p(":WU2Z     :Testing");
    assert_eq!(
        m.kind,
        Kind::Message {
            text: b"Testing",
            id: None,
            reply: Reply::None
        }
    );
}

#[test]
fn spec_ack_and_rej() {
    let m = p(":KB2ICI-14:ack003");
    assert_eq!(m.addressee, b"KB2ICI-14");
    assert_eq!(
        m.kind,
        Kind::Ack {
            id: id("003"),
            reply: Reply::None
        }
    );
    let m = p(":KB2ICI-14:rej003");
    assert_eq!(
        m.kind,
        Kind::Rej {
            id: id("003"),
            reply: Reply::None
        }
    );
}

#[test]
fn spec_bulletins_announcements_nws() {
    assert_eq!(
        p(":BLN3     :Snow expected in Tampa RSN").kind,
        Kind::Bulletin {
            line: b'3',
            group: b"",
            text: b"Snow expected in Tampa RSN"
        }
    );
    assert_eq!(
        p(":BLNQ     :Mt St Helen digi will be QRT this weekend").kind,
        Kind::Announcement {
            letter: b'Q',
            text: b"Mt St Helen digi will be QRT this weekend"
        }
    );
    assert_eq!(
        p(":BLN4WX   :Stand by your snowplows").kind,
        Kind::Bulletin {
            line: b'4',
            group: b"WX",
            text: b"Stand by your snowplows"
        }
    );
    // The NWS "{..." is a reference, not a number: it stays in the text.
    let m = p(":NWS-WARN :092010z,THUNDER_STORM,AR_ASHLEY,{S9JbA");
    assert_eq!(
        m.kind,
        Kind::Nws {
            name: b"WARN",
            text: b"092010z,THUNDER_STORM,AR_ASHLEY,{S9JbA"
        }
    );
}

#[test]
fn spec_telemetry_definitions() {
    let cases = [
        (
            ":N0QBF-11 :PARM.Battery,Btemp,ATemp,Pres,Alt,Camra,Chut,Sun,10m,ATV",
            Telemetry::Parm,
        ),
        (
            ":N0QBF-11 :UNIT.v/100,deg.F,deg.F,Mbar,Kft,Click,OPEN,on,on,hi",
            Telemetry::Unit,
        ),
        (
            ":N0QBF-11 :EQNS.0,5.2,0,0,.53,-32,3,4.39,49,-32,3,18,1,2,3",
            Telemetry::Eqns,
        ),
        (
            ":N0QBF-11 :BITS.10110000,N0QBF's Big Balloon",
            Telemetry::Bits,
        ),
    ];
    for (s, w) in cases {
        match p(s).kind {
            Kind::Telemetry { which, .. } => assert_eq!(which, w),
            k => panic!("{s}: {k:?}"),
        }
    }
}

#[test]
fn reply_ack_forms() {
    assert_eq!(
        p(":N0CALL-7 :Hi{AB}").kind,
        Kind::Message {
            text: b"Hi",
            id: Some(id("AB")),
            reply: Reply::Capable
        }
    );
    assert_eq!(
        p(":N0CALL-7 :Hi{AB}C4").kind,
        Kind::Message {
            text: b"Hi",
            id: Some(id("AB")),
            reply: Reply::Ack(id("C4"))
        }
    );
    assert_eq!(
        p(":N0CALL-7 :ackAB}C4").kind,
        Kind::Ack {
            id: id("AB"),
            reply: Reply::Ack(id("C4"))
        }
    );
    assert_eq!(
        p(":N0CALL-7 :ackAB}").kind,
        Kind::Ack {
            id: id("AB"),
            reply: Reply::Capable
        }
    );
}

#[test]
fn malformed_numbers_are_text() {
    // Each of these is not a well-formed number field, so the whole body
    // is message text without a number.
    for body in [
        "Hi{",
        "Hi{ab cd",
        "Hi{123456",
        "Hi{1}234567",
        "Hi{}12",
        "Hi{a-b",
    ] {
        let s = format!(":KX0AAA   :{body}");
        match p(&s).kind {
            Kind::Message { text, id, .. } => {
                assert_eq!(id, None, "{body}");
                assert_eq!(text, body.as_bytes());
            }
            k => panic!("{body}: {k:?}"),
        }
    }
    // A text that starts with "ack" but is not an ack.
    for body in ["acknowledged", "ack", "ack 12", "rej!", "ackAB}C-"] {
        let s = format!(":KX0AAA   :{body}");
        assert!(matches!(p(&s).kind, Kind::Message { .. }), "{body}");
    }
}

#[test]
fn malformed_fields_refused() {
    for s in [
        "",
        ":",
        ":KX0AAA:hi",
        ":KX0AAA    hi",
        ":         :blank addressee",
        "!KX0AAA   :hi",
        ":KX0\x01AAA  :ctrl",
        ":KX0A:AA  :colon",
    ] {
        assert!(parse(s.as_bytes()).is_none(), "{s:?}");
    }
}

#[test]
fn crlf_stripped() {
    assert_eq!(
        p(":KX0AAA   :Hello{12}\r\n").kind,
        Kind::Message {
            text: b"Hello",
            id: Some(id("12")),
            reply: Reply::Capable
        }
    );
}

#[test]
fn build_pads_and_upper_cases() {
    let mut out = [0u8; INFO_MAX];
    let n = build_message(
        b"n0call-7",
        b"Hello",
        Some(&id("01")),
        Reply::None,
        &mut out,
    )
    .unwrap();
    assert_eq!(&out[..n], b":N0CALL-7 :Hello{01");
    let n = build_message(b"W1BAW", b"x", None, Reply::None, &mut out).unwrap();
    assert_eq!(&out[..n], b":W1BAW    :x");
    let n = build_message(
        b"KX0AAA-15",
        b"x",
        Some(&id("A1")),
        Reply::Ack(id("ZZ")),
        &mut out,
    )
    .unwrap();
    assert_eq!(&out[..n], b":KX0AAA-15:x{A1}ZZ");
    let n = build_message(b"KX0AAA", b"x", Some(&id("A1")), Reply::Capable, &mut out).unwrap();
    assert_eq!(&out[..n], b":KX0AAA   :x{A1}");
}

#[test]
fn build_refuses_bad_addressee() {
    let mut out = [0u8; INFO_MAX];
    for a in [&b""[..], b"TOOLONGCALL", b"N0 CALL", b"N0:CALL", b"N0\x07"] {
        assert_eq!(
            build_message(a, b"x", None, Reply::None, &mut out),
            Err(BuildError::Addressee),
            "{a:?}"
        );
    }
}

#[test]
fn build_refuses_every_forbidden_character() {
    let mut out = [0u8; INFO_MAX];
    for c in 0u8..=255 {
        let text = [b'a', c, b'b'];
        let r = build_message(b"KX0AAA", &text, None, Reply::None, &mut out);
        let ok = (0x20..0x7F).contains(&c) && !b"|~{".contains(&c);
        if ok {
            assert!(r.is_ok(), "{c}");
        } else {
            assert_eq!(r, Err(BuildError::Forbidden(c)), "{c}");
        }
        // Bulletins allow '{' but not '|' or '~'.
        let r = build_bulletin(b'1', b"", &text, &mut out);
        let ok = (0x20..0x7F).contains(&c) && !b"|~".contains(&c);
        assert_eq!(r.is_ok(), ok, "bulletin {c}");
    }
}

#[test]
fn build_length_limits() {
    let mut out = [0u8; INFO_MAX];
    let t67 = [b'x'; 67];
    let t68 = [b'x'; 68];
    assert!(build_message(
        b"KX0AAA",
        &t67,
        Some(&id("ZZZZZ")),
        Reply::Ack(id("YYYYY")),
        &mut out
    )
    .is_ok());
    assert_eq!(
        build_message(b"KX0AAA", &t68, None, Reply::None, &mut out),
        Err(BuildError::TooLong)
    );
    assert_eq!(
        build_message(b"KX0AAA", b"", None, Reply::None, &mut out),
        Err(BuildError::Empty)
    );
    let mut small = [0u8; 12];
    assert_eq!(
        build_message(b"KX0AAA", b"hello", None, Reply::None, &mut small),
        Err(BuildError::Space)
    );
}

#[test]
fn message_number_edges() {
    assert!(Id::new(b"").is_none());
    assert!(Id::new(b"123456").is_none());
    assert!(Id::new(b"1 2").is_none());
    assert!(Id::new(b"a-1").is_none());
    assert_eq!(Id::new(b"1").unwrap().as_bytes(), b"1");
    assert_eq!(Id::new(b"aZ9x0").unwrap().as_bytes(), b"aZ9x0");
    // Case is kept: an ack must echo the number exactly.
    assert_ne!(Id::new(b"ab"), Id::new(b"AB"));
    // The last '{' starts the number; earlier ones are text... which a
    // builder would refuse, but a receiver keeps.
    assert_eq!(
        p(":KX0AAA   :a{b{12").kind,
        Kind::Message {
            text: b"a{b",
            id: Some(id("12")),
            reply: Reply::None
        }
    );
}

#[test]
fn ack_builds_echo_the_field() {
    let mut out = [0u8; INFO_MAX];
    let n = build_ack(b"kb2ici-14", &id("003"), Reply::None, false, &mut out).unwrap();
    assert_eq!(&out[..n], b":KB2ICI-14:ack003");
    let n = build_ack(b"KB2ICI-14", &id("003"), Reply::None, true, &mut out).unwrap();
    assert_eq!(&out[..n], b":KB2ICI-14:rej003");
    let n = build_ack(
        b"N0CALL-7",
        &id("AB"),
        Reply::Ack(id("C4")),
        false,
        &mut out,
    )
    .unwrap();
    assert_eq!(&out[..n], b":N0CALL-7 :ackAB}C4");
}

#[test]
fn bulletin_builds() {
    let mut out = [0u8; INFO_MAX];
    let n = build_bulletin(b'3', b"", b"Snow expected", &mut out).unwrap();
    assert_eq!(&out[..n], b":BLN3     :Snow expected");
    let n = build_bulletin(b'4', b"wx", b"Plows", &mut out).unwrap();
    assert_eq!(&out[..n], b":BLN4WX   :Plows");
    let n = build_announcement(b'Q', b"Net tonight", &mut out).unwrap();
    assert_eq!(&out[..n], b":BLNQ     :Net tonight");
    assert_eq!(
        build_bulletin(b'A', b"", b"x", &mut out),
        Err(BuildError::Bulletin)
    );
    assert_eq!(
        build_bulletin(b'1', b"TOOLONG", b"x", &mut out),
        Err(BuildError::Bulletin)
    );
    assert_eq!(
        build_bulletin(b'1', b"W X", b"x", &mut out),
        Err(BuildError::Bulletin)
    );
    assert_eq!(
        build_announcement(b'q', b"x", &mut out),
        Err(BuildError::Bulletin)
    );
    assert_eq!(
        build_announcement(b'1', b"x", &mut out),
        Err(BuildError::Bulletin)
    );
}

#[test]
fn round_trips() {
    let mut rng = Rng(7);
    let mut out = [0u8; INFO_MAX];
    let alnum = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    for _ in 0..5000 {
        let tl = 1 + (rng.next_u32() % 67) as usize;
        let text: Vec<u8> = (0..tl)
            .map(|_| loop {
                let c = 0x20 + (rng.next_u32() % 95) as u8;
                if !b"|~{".contains(&c) {
                    break c;
                }
            })
            .collect();
        let rid = |rng: &mut Rng| {
            let n = 1 + (rng.next_u32() % 5) as usize;
            let v: Vec<u8> = (0..n)
                .map(|_| alnum[(rng.next_u32() % alnum.len() as u32) as usize])
                .collect();
            Id::new(&v).unwrap()
        };
        let mm = rid(&mut rng);
        let reply = match rng.next_u32() % 3 {
            0 => Reply::None,
            1 => Reply::Capable,
            _ => Reply::Ack(rid(&mut rng)),
        };
        let n = build_message(b"KX0AAA-3", &text, Some(&mm), reply, &mut out).unwrap();
        let m = parse(&out[..n]).unwrap();
        assert_eq!(m.addressee, b"KX0AAA-3");
        // Text that itself looks like "ack..." parses as an ack; skip those.
        if let Kind::Message {
            text: t,
            id,
            reply: r,
        } = m.kind
        {
            // Trailing spaces and CR/LF are kept except CR/LF are chomped
            // from the body end; our text has no CR/LF.
            assert_eq!(t, &text[..]);
            assert_eq!(id, Some(mm));
            assert_eq!(r, reply);
        } else {
            assert!(text.starts_with(b"ack") || text.starts_with(b"rej"));
        }
        let n = build_ack(b"KX0AAA-3", &mm, reply, rng.next_u32() & 1 == 0, &mut out).unwrap();
        match parse(&out[..n]).unwrap().kind {
            Kind::Ack { id, reply: r } | Kind::Rej { id, reply: r } => {
                assert_eq!(id, mm);
                assert_eq!(r, reply);
            }
            k => panic!("{k:?}"),
        }
    }
}

#[test]
fn fuzz_never_panics() {
    let mut rng = Rng(99);
    let seeds: [&[u8]; 6] = [
        b":KX0AAA   :ackAB}C4",
        b":KX0AAA   :Hi{12}34",
        b":BLN4WX   :Plows",
        b":NWS-WARN :x{y",
        b":N0QBF-11 :PARM.a,b",
        b":BLNQ     :x",
    ];
    for i in 0..200_000u32 {
        let mut v = seeds[(i % 6) as usize].to_vec();
        let edits = 1 + rng.next_u32() % 4;
        for _ in 0..edits {
            match rng.next_u32() % 4 {
                0 if !v.is_empty() => {
                    let k = (rng.next_u32() as usize) % v.len();
                    v[k] = rng.next_u32() as u8;
                }
                1 if !v.is_empty() => {
                    let k = (rng.next_u32() as usize) % v.len();
                    v.truncate(k);
                }
                2 => v.push(b"{}:ackrej 0aZ\r"[(rng.next_u32() % 14) as usize]),
                _ => {
                    let k = (rng.next_u32() as usize) % (v.len() + 1);
                    v.insert(k, rng.next_u32() as u8);
                }
            }
        }
        if let Some(m) = parse(&v) {
            assert!(!m.addressee.is_empty() && m.addressee.len() <= 9);
        }
    }
}
