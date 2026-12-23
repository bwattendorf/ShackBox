use kmem::{check, expand, Context, Cut, Error, Memories, MEMS};

fn ctx() -> Context<'static> {
    Context {
        mycall: "N0CALL",
        call: "k1abc",
        rst: "599",
        serial: 9,
        exch: "MA",
        name: "BOB",
        class: "2A",
        section: "RI",
        grid: "EM10",
    }
}

fn fill(t: &str, how: Cut) -> Result<String, Error> {
    let mut out = [0u8; 128];
    let n = expand(t, &ctx(), how, &mut out)?;
    Ok(String::from_utf8(out[..n].to_vec()).unwrap())
}

#[test]
fn fields_and_cut_numbers() {
    assert_eq!(
        fill("{CALL} {RST} {NR}", Cut::None).unwrap(),
        "K1ABC 599 009"
    );
    assert_eq!(
        fill("{CALL} {RST} {NR}", Cut::ZeroNine).unwrap(),
        "K1ABC 5NN TTN"
    );
    assert_eq!(
        fill("{CALL} {RST} {NR}", Cut::All).unwrap(),
        "K1ABC ENN TTN"
    );
    assert_eq!(fill("tu {mycall}", Cut::ZeroNine).unwrap(), "TU N0CALL");
    assert_eq!(
        fill("{MYCALLS}", Cut::ZeroNine).unwrap_err(),
        Error::UnknownField(0)
    );
    assert_eq!(
        fill("TU {MYCALL} FD", Cut::ZeroNine).unwrap(),
        "TU N0CALL FD"
    );
    // The call itself is never cut (N0CALL keeps its zero).
    assert_eq!(
        fill("{MYCALL} {CLASS} {SECT}", Cut::All).unwrap(),
        "N0CALL 2A RI"
    );
    assert_eq!(
        fill("{NAME} {EXCH} {GRID}", Cut::None).unwrap(),
        "BOB MA EM10"
    );
    let mut out = [0u8; 64];
    let big = Context {
        serial: 1234,
        ..ctx()
    };
    let n = expand("{NR}", &big, Cut::All, &mut out).unwrap();
    assert_eq!(&out[..n], b"AUV4");
    let zero = Context { serial: 0, ..ctx() };
    let n = expand("{NR}", &zero, Cut::None, &mut out).unwrap();
    assert_eq!(&out[..n], b"000");
}

#[test]
fn spaces_braces_and_prosigns() {
    assert_eq!(fill("  {CALL}   TU  ", Cut::None).unwrap(), "K1ABC TU");
    assert_eq!(fill("{CALL} <AR>", Cut::None).unwrap(), "K1ABC <AR>");
    assert_eq!(fill("{{X}}", Cut::None).unwrap_err(), Error::NotSendable(0));
    assert_eq!(
        fill("CQ <ZZ>", Cut::None).unwrap_err(),
        Error::NotSendable(3)
    );
    assert_eq!(fill("CQ #", Cut::None).unwrap_err(), Error::NotSendable(3));
    assert_eq!(fill("CQ é", Cut::None).unwrap_err(), Error::NotSendable(3));
}

#[test]
fn errors_never_give_half_a_message() {
    assert_eq!(fill("{CALL", Cut::None).unwrap_err(), Error::Brace(0));
    assert_eq!(fill("CALL}", Cut::None).unwrap_err(), Error::Brace(4));
    assert_eq!(
        fill("{QTH}", Cut::None).unwrap_err(),
        Error::UnknownField(0)
    );
    let empty = Context {
        call: "  ",
        ..ctx()
    };
    let mut out = [0u8; 64];
    assert_eq!(
        expand("TU {CALL}", &empty, Cut::None, &mut out),
        Err(Error::Empty(3))
    );
    let mut small = [0u8; 8];
    assert_eq!(
        expand("{CALL} {RST} {NR}", &ctx(), Cut::None, &mut small),
        Err(Error::TooLong)
    );
    assert!(check("{MYCALL} {CALL} {RST} {NR} {EXCH} {NAME} {CLASS} {SECT} {GRID} {{}}").is_ok());
}

#[test]
fn memories() {
    let m = Memories::contest_defaults();
    let mut out = [0u8; 128];
    let expect = [
        "CQ TEST N0CALL N0CALL TEST",
        "K1ABC 5NN TTN",
        "TU N0CALL TEST",
        "N0CALL",
        "TTN TTN",
        "K1ABC",
        "QRZ?",
        "AGN?",
    ];
    for (i, e) in expect.iter().enumerate() {
        let n = m.expand(i, &ctx(), Cut::ZeroNine, &mut out).unwrap();
        assert_eq!(std::str::from_utf8(&out[..n]).unwrap(), *e, "F{}", i + 1);
    }
    let mut m = Memories::new();
    assert_eq!(m.set(0, "{BAD}"), Err(Error::UnknownField(0)));
    assert_eq!(m.get(0), "");
    assert_eq!(m.set(MEMS, "CQ"), Err(Error::TooLong));
    assert_eq!(m.set(1, &"A".repeat(65)), Err(Error::TooLong));
    m.set(1, "QRL?").unwrap();
    assert_eq!(m.get(1), "QRL?");
    assert_eq!(m.expand(5, &ctx(), Cut::None, &mut out), Ok(0));
}

#[test]
fn the_keyer_takes_every_character() {
    // Whatever expands is sendable: every byte is known to cw::morse.
    let mut out = [0u8; 128];
    for t in [
        "{CALL} 5NN {NR}",
        "CQ FD {MYCALL} {MYCALL} K",
        "{CLASS} {SECT} <BK>",
        "R {NR} TU 73",
    ] {
        let n = expand(t, &ctx(), Cut::All, &mut out).unwrap();
        let s = std::str::from_utf8(&out[..n]).unwrap();
        let plain = s.replace("<BK>", "");
        assert!(
            plain
                .chars()
                .all(|c| c == ' ' || cw::morse::code_of(c).is_some()),
            "{s}"
        );
    }
    // Random junk templates: errors or sendable text, never a panic.
    let mut x = 12345u64;
    for _ in 0..20000 {
        let len = (x % 40) as usize;
        let t: String = (0..len)
            .map(|_| {
                x ^= x << 13;
                x ^= x >> 7;
                x ^= x << 17;
                b"{}<>ABC NR CALL RST 059?#"[(x % 25) as usize] as char
            })
            .collect();
        if let Ok(n) = expand(&t, &ctx(), Cut::ZeroNine, &mut out) {
            assert!(n <= out.len());
        }
    }
}
