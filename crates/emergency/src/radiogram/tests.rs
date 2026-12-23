//! Tests of the radiogram module. Section numbers are those of the ARRL
//! NTS Methods and Practices Guidelines, chapter 1 (W3YVQ.v1.04-5/02);
//! names, places and numbers are made up (W1BAW and W1AW excepted; the
//! telephone numbers are in 555-0100..0199).

use super::*;

fn rg() -> Radiogram {
    let mut r = Radiogram::EMPTY;
    r.number = 207;
    r.precedence = Precedence::Welfare;
    r.handling.set(Hx::G);
    assert!(r.station.try_set(b"W1BAW").is_ok());
    assert!(r.place.try_set(b"ANYTOWN RI").is_ok());
    r.time = Some(1830);
    assert!(r.zone.try_set(b"Z").is_ok());
    r.month = 12;
    r.day = 20;
    assert!(r.push_address(b"JANE EXAMPLE"));
    assert!(r.push_address(b"12 SAMPLE STREET APT 3"));
    assert!(r.push_address(b"OTHERTOWN CT 06000"));
    assert!(r.phone.try_set(b"401 555 0142").is_ok());
    assert!(r
        .set_text(
            b"ALL SAFE AT SHELTER 2 X ROAD CLOSED BY FLOOD X WILL CALL WHEN PHONES WORK X LOVE",
            true
        )
        .is_ok());
    assert!(r.signature.try_set(b"BOB SAMPLE").is_ok());
    r
}

fn full() -> Radiogram {
    let mut r = rg();
    r.service = true;
    r.test = true;
    r.precedence = Precedence::Priority;
    r.handling = Handling::default();
    assert!(r.handling.add_group(b"HXA50"));
    assert!(r.handling.add_group(b"HXC"));
    assert!(r.handling.add_group(b"HXB24"));
    assert!(r.address_note.try_set(b"DAYTIME PHONE ONLY").is_ok());
    assert!(r.set_text(b"TEST MESSAGE X ALL SAFE", true).is_ok());
    assert!(r.signature_note.try_set(b"REPLY VIA W1BAW").is_ok());
    assert!(r.received.station.try_set(b"N0CALL").is_ok());
    assert!(r.received.when.try_set(b"DEC 20 1900Z").is_ok());
    assert!(r.sent.station.try_set(b"W1AW").is_ok());
    assert!(r.sent.when.try_set(b"DEC 20 2005Z").is_ok());
    r
}

fn b(r: &Radiogram, opts: BuildOpts) -> String {
    let mut buf = [0u8; 4096];
    match build(r, opts, &mut buf) {
        Ok(n) => String::from_utf8_lossy(&buf[..n]).into_owned(),
        Err(e) => panic!("{e:?}"),
    }
}

fn p(s: &str) -> Result<(Radiogram, Warnings), ParseError> {
    let mut r = Radiogram::EMPTY;
    parse(s.as_bytes(), &mut r).map(|w| (r, w))
}

const LF: BuildOpts = BuildOpts {
    groups_per_line: 5,
    crlf: false,
    nr: true,
};

// ------------------------------------------------------------ the check

#[test]
fn counting_examples_of_mpg_1_3_4() {
    // 1.3.4: each line's three examples are one, two and three groups.
    let rows: [[&str; 3]; 7] = [
        ["X", "THANKS X", "X X 73"],
        ["145R67", "555 5678", "301 555 3456"],
        ["34TH", "34 TH", "55 DASH 56XA"],
        ["34TH/CMD", "34TH CMD", "34 TH CMD"],
        ["SIXTY", "ARL SIXTY", "ARL SIXTY SEVEN"],
        ["FIFTEEN", "FIFTY SIXTH", "THREE ZERO SIX"],
        ["7035R7KHZ", "7035R7 KHZ", "7035 DECIMAL 7"],
    ];
    for row in rows {
        for (want, t) in (1u16..).zip(row) {
            assert_eq!(count_groups(t.as_bytes()), want, "{t}");
        }
    }
    // The first row's "THANKS X" and "X X 73" are the 1.3.4 examples with
    // X; a slash standing alone is a group too (1.3.1).
    assert_eq!(count_groups(b"HOPE / TO"), 3);
    // Line breaks and runs of spaces separate groups like one space.
    assert_eq!(count_groups(b"  A\r\nB\t C  "), 3);
    assert_eq!(count_groups(b""), 0);
}

#[test]
fn worked_examples_with_their_checks() {
    // 1.1.5 / 1.0.2: check 12.
    let t = b"THANKS FOR MESSAGE X HOPE TO SEE YOU AT HAMFEST X 73";
    assert_eq!(
        Check::of(t),
        Check {
            arl: false,
            count: 12,
            corrected: None
        }
    );
    // 1.3: an ARL numbered radiogram, check ARL 25.
    let t = b"ARL FORTY SIX X DO YOU WANT THE 304/BA EQUIPMENT QUERY THE SIX DASH B \
              TYPE IS NO LONGER AVAILABLE X CU ON 7013R5 73";
    assert_eq!(
        Check::of(t),
        Check {
            arl: true,
            count: 25,
            corrected: None
        }
    );
    // The preamble examples of 1.1.5 read back with those checks.
    let msg = |pre: &str, text: &str| {
        format!("{pre}\nJANE EXAMPLE\nANYTOWN RI\nBT\n{text}\nBT\nDIANA\nAR\n")
    };
    let thanks = "THANKS FOR MESSAGE X HOPE\nTO SEE YOU AT HAMFEST\nX 73";
    let (r, w) = match p(&msg("1 R HXE W1AW 12 NEWINGTON CT 1830Z JUL 1", thanks)) {
        Ok(x) => x,
        Err(e) => panic!("{e:?}"),
    };
    assert_eq!(w, Warnings(0));
    assert_eq!(r.number, 1);
    assert_eq!(r.precedence, Precedence::Routine);
    assert!(r.handling.has(Hx::E));
    assert_eq!(r.station.as_str(), "W1AW");
    assert_eq!(r.check.count, 12);
    assert_eq!(r.place.as_str(), "NEWINGTON CT");
    assert_eq!((r.time, r.zone.as_str()), (Some(1830), "Z"));
    assert_eq!((r.month, r.day), (7, 1));
    // The ARL 12 form of the same preamble: the check reads, and with no
    // ARL group in this text the extra ARL is a warning.
    let (r, w) = match p(&msg("1 R HXE W1AW ARL 12 NEWINGTON CT 1830Z JUL 1", thanks)) {
        Ok(x) => x,
        Err(e) => panic!("{e:?}"),
    };
    assert!(r.check.arl);
    assert_eq!(w, Warnings(Warnings::ARL_EXTRA));
}

#[test]
fn wrong_checks_are_warnings_and_corrections_count() {
    let mut r = rg();
    assert_eq!(r.warnings(), Warnings(0));
    r.check.count += 1;
    assert_eq!(r.warnings(), Warnings(Warnings::CHECK_MISMATCH));
    // 1.1.5: a relay keeps the received check and adds its own count.
    r.check.corrected = Some(count_groups(r.text.as_bytes()));
    assert_eq!(r.warnings(), Warnings(0));
    let s = b(&r, LF);
    assert!(
        s.starts_with("NR 207 W HXG W1BAW 19/18 ANYTOWN RI 1830Z DEC 20\n"),
        "{s}"
    );
    // A wrong check still builds and reads back, flagged.
    r.check.corrected = None;
    let (back, w) = match p(&b(&r, LF)) {
        Ok(x) => x,
        Err(e) => panic!("{e:?}"),
    };
    assert_eq!(back, r);
    assert!(w.has(Warnings::CHECK_MISMATCH));
    // ARL in the text without ARL in the check.
    let mut r = rg();
    assert!(r.set_text(b"ARL FIFTY X LOVE", false).is_ok());
    r.check.count = 4;
    assert_eq!(r.warnings(), Warnings(Warnings::ARL_MISSING));
    r.check.arl = true;
    assert_eq!(r.warnings(), Warnings(0));
}

#[test]
fn check_field_reads_its_forms() {
    let c = |s: &str| Check::parse(s.as_bytes());
    assert_eq!(
        c("12"),
        Some(Check {
            arl: false,
            count: 12,
            corrected: None
        })
    );
    assert_eq!(
        c("arl  12"),
        Some(Check {
            arl: true,
            count: 12,
            corrected: None
        })
    );
    assert_eq!(
        c("ARL 13/12"),
        Some(Check {
            arl: true,
            count: 13,
            corrected: Some(12)
        })
    );
    for bad in ["", "ARL", "12 13", "1/2/3", "X", "12/", "-1", "99999"] {
        assert_eq!(c(bad), None, "{bad}");
    }
}

#[test]
fn other_warnings() {
    let mut r = rg();
    assert!(r.set_text(b"ALL WELL X", true).is_ok());
    assert!(r.warnings().has(Warnings::ENDS_WITH_X));
    assert!(r.set_text(b"ALL WELL. SEE YOU", true).is_ok());
    assert!(r.warnings().has(Warnings::TEXT_CHARS));
    assert!(r.set_text(b"all well", true).is_ok());
    assert!(r.warnings().has(Warnings::TEXT_CHARS));
    let long = "WORD ".repeat(26);
    assert!(r.set_text(long.as_bytes(), true).is_ok());
    assert_eq!(r.warnings(), Warnings(Warnings::LONG_TEXT));
    let long = "WORD ".repeat(25);
    assert!(r.set_text(long.as_bytes(), true).is_ok());
    assert_eq!(r.warnings(), Warnings(0));
    // 1.1.2: an exercise says so in its text.
    let mut r = rg();
    r.test = true;
    assert_eq!(r.warnings(), Warnings(Warnings::TEST_NOT_IN_TEXT));
    assert!(r.set_text(b"EXERCISE X ALL SAFE", true).is_ok());
    assert_eq!(r.warnings(), Warnings(0));
}

// ------------------------------------------- precedence and handling

#[test]
fn every_precedence_with_and_without_test() {
    for (pr, letter, word) in [
        (Precedence::Routine, "R", "routine"),
        (Precedence::Welfare, "W", "Welfare"),
        (Precedence::Priority, "P", "PRIORITY"),
        (Precedence::Emergency, "EMERGENCY", "emergency"),
    ] {
        assert_eq!(Precedence::parse(letter.as_bytes()), Some(pr));
        assert_eq!(Precedence::parse(word.as_bytes()), Some(pr));
        assert_eq!(
            Precedence::parse(letter.to_lowercase().as_bytes()),
            Some(pr)
        );
        assert_eq!(pr.text(), letter.as_bytes());
        for test in [false, true] {
            let mut r = rg();
            r.precedence = pr;
            r.test = test;
            let s = b(&r, LF);
            let want = if test {
                format!("NR 207 TEST {letter} HXG ")
            } else {
                format!("NR 207 {letter} HXG ")
            };
            assert!(s.starts_with(&want), "{s}");
            assert_eq!(p(&s).map(|x| x.0), Ok(r));
            // Read with the word and in lower case too.
            let s2 = s
                .replacen(&format!(" {letter} "), &format!(" {word} "), 1)
                .to_lowercase();
            assert_eq!(
                p(&s2).map(|x| (x.0.precedence, x.0.test)),
                Ok((pr, test)),
                "{s2}"
            );
        }
    }
    // MPG 1.1.2: EMERGENCY is always spelled out.
    assert_eq!(Precedence::parse(b"E"), None);
    assert_eq!(Precedence::parse(b"X"), None);
}

#[test]
fn every_handling_instruction() {
    let one = |g: &str| {
        let mut h = Handling::default();
        assert!(h.add_group(g.as_bytes()), "{g}");
        h
    };
    let h = one("HXA");
    assert!(h.has(Hx::A) && h.a_miles == 0 && h.valid());
    let h = one("hxa50");
    assert_eq!((h.has(Hx::A), h.a_miles), (true, 50));
    let h = one("HXB24");
    assert_eq!((h.has(Hx::B), h.b_hours), (true, 24));
    for (g, x) in [
        ("HXC", Hx::C),
        ("HXD", Hx::D),
        ("HXE", Hx::E),
        ("HXG", Hx::G),
    ] {
        let h = one(g);
        assert!(h.has(x));
        assert_eq!(h.codes.count_ones(), 1);
    }
    let h = one("HXF15");
    assert_eq!((h.has(Hx::F), h.f_date), (true, 15));
    // 1.1.3: combined with one HX when none carries a number.
    let h = one("HXCE");
    assert!(h.has(Hx::C) && h.has(Hx::E));
    for bad in [
        "HX", "HXB", "HXF", "HXC5", "HXAA", "HXH", "HXA0", "HXB0", "HX5", "H", "HXA50C",
    ] {
        let mut h = Handling::default();
        assert!(!h.add_group(bad.as_bytes()), "{bad}");
        assert_eq!(h, Handling::default());
    }
    let mut h = one("HXC");
    assert!(!h.add_group(b"HXC"), "each code once");
    // Written as 1.1.3 shows: NR 27 R HXAC W1AW, NR 27 R HXA50 HXC W1AW.
    let wr = |h: Handling| {
        let mut r = rg();
        r.handling = h;
        let s = b(&r, LF);
        let start = s.find(" W ").map(|i| i + 3).unwrap_or(0);
        let end = s.find(" W1BAW").unwrap_or(0);
        s[start..end].to_string()
    };
    let mut h = Handling::default();
    h.set(Hx::A);
    h.set(Hx::C);
    assert_eq!(wr(h), "HXAC");
    h.a_miles = 50;
    assert_eq!(wr(h), "HXA50 HXC");
    let mut all = Handling::default();
    for g in ["HXA", "HXB12", "HXC", "HXD", "HXE", "HXF3", "HXG"] {
        assert!(all.add_group(g.as_bytes()), "{g}");
    }
    assert_eq!(wr(all), "HXA HXB12 HXC HXD HXE HXF3 HXG");
    // Every subset round-trips through the layout.
    for codes in 0u8..0x80 {
        let mut h = Handling {
            codes,
            ..Handling::default()
        };
        if h.has(Hx::B) {
            h.b_hours = 6;
        }
        if h.has(Hx::F) {
            h.f_date = 28;
        }
        let mut r = rg();
        r.handling = h;
        assert_eq!(p(&b(&r, LF)).map(|x| x.0.handling), Ok(h), "{codes:#x}");
    }
}

// ------------------------------------------------------------ layout

#[test]
fn layout_is_as_documented() {
    let s = b(&full(), LF);
    let want = "SVC NR 207 TEST P HXA50 HXB24 HXC W1BAW 5 ANYTOWN RI 1830Z DEC 20\n\
JANE EXAMPLE\n\
12 SAMPLE STREET APT 3\n\
OTHERTOWN CT 06000\n\
401 555 0142\n\
OP NOTE DAYTIME PHONE ONLY\n\
BT\n\
TEST MESSAGE X ALL SAFE\n\
BT\n\
BOB SAMPLE\n\
OP NOTE REPLY VIA W1BAW\n\
AR\n\
RCVD N0CALL DEC 20 1900Z\n\
SENT W1AW DEC 20 2005Z\n";
    assert_eq!(s, want);
}

#[test]
fn round_trips() {
    let mut no_time = rg();
    no_time.time = None;
    no_time.zone = Text::new();
    let mut no_phone = rg();
    no_phone.phone = Text::new();
    let mut local = rg();
    assert!(local.zone.try_set(b"EDT").is_ok());
    let mut unmarked = rg();
    unmarked.zone = Text::new();
    let mut one_line = rg();
    one_line.address.truncate(1);
    let mut six = rg();
    for l in ["LINE FOUR", "LINE FIVE", "LINE SIX"] {
        assert!(six.push_address(l.as_bytes()));
    }
    assert!(!six.push_address(b"SEVEN"));
    let mut hx_call = rg();
    hx_call.handling = Handling::default();
    assert!(hx_call.station.try_set(b"HX9ABC").is_ok());
    let mut arl = rg();
    assert!(arl
        .set_text(b"ARL FORTY SIX X DO YOU WANT THE 304/BA EQUIPMENT", true)
        .is_ok());
    let mut long = rg();
    let text = vec!["GROUPXX"; TEXT_MAX / 8].join(" ");
    assert!(long.set_text(text.as_bytes(), true).is_ok());
    assert_eq!(long.text.len(), TEXT_MAX - 1);
    for r in [
        rg(),
        full(),
        no_time,
        no_phone,
        local,
        unmarked,
        one_line,
        six,
        hx_call,
        arl,
        long,
    ] {
        for groups_per_line in [5u8, 10] {
            for crlf in [false, true] {
                for nr in [true, false] {
                    let s = b(
                        &r,
                        BuildOpts {
                            groups_per_line,
                            crlf,
                            nr,
                        },
                    );
                    match p(&s) {
                        Ok((back, _)) => assert_eq!(back, r, "{s}"),
                        Err(e) => panic!("{e:?}\n{s}"),
                    }
                    // Text lines hold at most groups_per_line groups.
                    let body: Vec<&str> = s.split("BT").nth(1).unwrap_or("").lines().collect();
                    for l in body {
                        assert!(count_groups(l.as_bytes()) <= u16::from(groups_per_line));
                    }
                }
            }
        }
    }
}

#[test]
fn reads_around_headers_and_without_ar() {
    let s = format!(
        "Date: Sun, 20 Dec 2026 19:00\r\nFrom: W1BAW\r\nSubject: radiogram\r\n\r\n{}",
        b(&rg(), BuildOpts::default())
    );
    assert_eq!(p(&s).map(|x| x.0), Ok(rg()));
    // Number alone (no NR), lower case, extra blank lines and spaces.
    let s = b(&rg(), LF)
        .replacen("NR ", "", 1)
        .to_lowercase()
        .replace("\nbt\n", "\n\n  bt  \n\n");
    let (r, _) = match p(&s) {
        Ok(x) => x,
        Err(e) => panic!("{e:?}\n{s}"),
    };
    assert_eq!(r.station.as_str(), "W1BAW");
    assert_eq!(r.address.as_slice()[0].as_str(), "jane example");
    // No AR: read, flagged.
    let s = b(&rg(), LF).replace("AR\n", "");
    assert_eq!(p(&s).map(|x| x.1), Ok(Warnings(Warnings::NO_AR)));
    // Lines after the records are left alone.
    let s = format!("{}73 and thanks\nmore\n", b(&full(), LF));
    assert_eq!(p(&s).map(|x| x.0), Ok(full()));
}

#[test]
fn parse_errors_name_the_line() {
    let good = b(&full(), LF);
    let e = |s: &str| p(s).err();
    let ek = |s: &str| p(s).err().map(|e| e.kind);
    assert_eq!(e(""), Some(perr(0, ParseErrorKind::NoPreamble)));
    assert_eq!(e("\n \n"), Some(perr(0, ParseErrorKind::NoPreamble)));
    for (from, to, kind) in [
        (
            "NR 207 ",
            "NR 0207 ",
            ParseErrorKind::Preamble(Field::Number),
        ),
        (
            "NR 207 ",
            "NR SEVEN ",
            ParseErrorKind::Preamble(Field::Number),
        ),
        (" TEST P ", " TEST Q ", ParseErrorKind::Precedence),
        (
            " W1BAW 5 ",
            " QQQ 5 ",
            ParseErrorKind::Preamble(Field::Station),
        ),
        (" W1BAW 5 ", " W1BAW SIX ", ParseErrorKind::Check),
        (
            " 5 ANYTOWN RI",
            " 5",
            ParseErrorKind::Preamble(Field::Place),
        ),
        (
            "DEC 20\n",
            "DEC 32\n",
            ParseErrorKind::Preamble(Field::Date),
        ),
        (
            "DEC 20\n",
            "XYZ 20\n",
            ParseErrorKind::Preamble(Field::Date),
        ),
        (
            "DEC 20\n",
            "DEC 05\n",
            ParseErrorKind::Preamble(Field::Date),
        ),
    ] {
        let s = good.replacen(from, to, 1);
        assert_eq!(e(&s), Some(perr(1, kind)), "{s}");
    }
    // Missing BTs and signature.
    let s: String = good.lines().take(6).map(|l| format!("{l}\n")).collect();
    assert_eq!(
        e(&s),
        Some(perr(6, ParseErrorKind::Missing(Field::Address)))
    );
    // With both BTs gone the address block overflows first.
    let s = good.replacen("BT\n", "", 1).replacen("BT\n", "", 1);
    assert!(matches!(ek(&s), Some(ParseErrorKind::Unexpected)));
    let s = good.replacen("\nBT\nBOB", "\nBOB", 1);
    assert!(matches!(ek(&s), Some(ParseErrorKind::Missing(Field::Text))));
    let s: String = good.split("BOB SAMPLE").next().unwrap_or("").to_string();
    assert!(matches!(
        ek(&s),
        Some(ParseErrorKind::Missing(Field::Signature))
    ));
    // A second signature line.
    let s = good.replacen("BOB SAMPLE\n", "BOB SAMPLE\nSECOND LINE\n", 1);
    assert_eq!(e(&s), Some(perr(11, ParseErrorKind::Unexpected)));
    // Seven address lines.
    let s = good.replacen("JANE EXAMPLE\n", "A\nB\nC\nD\nE\nJANE EXAMPLE\n", 1);
    assert!(matches!(ek(&s), Some(ParseErrorKind::Unexpected)));
    // An address line too long.
    let s = good.replacen("JANE EXAMPLE", &"J".repeat(61), 1);
    assert_eq!(
        e(&s),
        Some(perr(2, ParseErrorKind::Value(TextError::TooLong)))
    );
    // A record twice.
    let s = format!("{good}RCVD N0CALL DEC 21\n");
    assert_eq!(e(&s), Some(perr(15, ParseErrorKind::Unexpected)));
    // The form handed in is untouched on an error.
    let mut r = rg();
    assert!(parse(b"NR 1 Q", &mut r).is_err());
    assert_eq!(r, rg());
}

#[test]
fn validate_refuses_what_would_not_read_back() {
    let check = |f: &dyn Fn(&mut Radiogram), want: Field| {
        let mut r = rg();
        f(&mut r);
        assert_eq!(r.validate(), Err(want));
        let mut buf = [0u8; 2048];
        assert_eq!(build(&r, LF, &mut buf), Err(BuildError::Field(want)));
    };
    assert_eq!(rg().validate(), Ok(()));
    check(&|r| r.number = 0, Field::Number);
    check(&|r| r.number = NUMBER_MAX + 1, Field::Number);
    check(&|r| r.handling.codes = 1 << Hx::B as u8, Field::Handling);
    check(&|r| r.handling.a_miles = 5, Field::Handling);
    check(
        &|r| assert!(r.station.try_set(b"W1 BAW").is_ok()),
        Field::Station,
    );
    check(
        &|r| assert!(r.station.try_set(b"NOCALL").is_ok()),
        Field::Station,
    );
    check(
        &|r| assert!(r.place.try_set(b"ANYTOWN, RI").is_ok()),
        Field::Place,
    );
    check(
        &|r| assert!(r.place.try_set(b" ANYTOWN").is_ok()),
        Field::Place,
    );
    check(
        &|r| assert!(r.place.try_set(b"ROUTE 1830").is_ok()),
        Field::Place,
    );
    check(&|r| r.time = Some(2400), Field::Time);
    check(&|r| assert!(r.zone.try_set(b"edt").is_ok()), Field::Time);
    check(
        &|r| {
            r.time = None;
        },
        Field::Time,
    );
    check(&|r| r.month = 13, Field::Date);
    check(&|r| r.day = 0, Field::Date);
    check(
        &|r| {
            r.month = 4;
            r.day = 31;
        },
        Field::Date,
    );
    check(&|r| r.address.truncate(0), Field::Address);
    check(
        &|r| assert!(r.address.lines[1].try_set(b"BT").is_ok()),
        Field::Address,
    );
    check(
        &|r| assert!(r.address.lines[1].try_set(b"op note hi").is_ok()),
        Field::Address,
    );
    check(
        &|r| assert!(r.address.lines[1].try_set(b"123 456").is_ok()),
        Field::Address,
    );
    check(
        &|r| assert!(r.address.lines[1].try_set(b"RCVD X").is_ok()),
        Field::Address,
    );
    check(
        &|r| assert!(r.phone.try_set(b"401-555-0142").is_ok()),
        Field::Phone,
    );
    check(
        &|r| assert!(r.address_note.try_set(b"AR").is_ok()),
        Field::AddressNote,
    );
    check(&|r| r.text = Text::new(), Field::Text);
    check(&|r| assert!(r.text.try_set(b"A  B").is_ok()), Field::Text);
    check(&|r| assert!(r.text.try_set(b"A BT B").is_ok()), Field::Text);
    check(&|r| r.signature = Text::new(), Field::Signature);
    check(
        &|r| assert!(r.signature.try_set(b"AR").is_ok()),
        Field::Signature,
    );
    check(
        &|r| assert!(r.received.when.try_set(b"DEC 20").is_ok()),
        Field::Records,
    );
    // Feb 29 is allowed (no year in a radiogram date).
    let mut r = rg();
    r.month = 2;
    r.day = 29;
    assert_eq!(r.validate(), Ok(()));
}

#[test]
fn view_wraps_to_the_width() {
    let mut r = full();
    let long = "SHELTER2 ".repeat(20);
    assert!(r.set_text(long.as_bytes(), true).is_ok());
    for width in [20u8, 24, 40, 64, 120] {
        let mut buf = [0u8; 4096];
        let n = match view(&r, width, &mut buf) {
            Ok(n) => n,
            Err(e) => panic!("{e:?}"),
        };
        let s = String::from_utf8_lossy(&buf[..n]);
        for l in s.lines() {
            assert!(l.len() <= usize::from(width), "{width}: {l:?}");
        }
        let words: Vec<&str> = s.split_whitespace().collect();
        let built = b(&r, LF);
        let want: Vec<&str> = built.split_whitespace().collect();
        assert_eq!(words, want);
    }
    let mut buf = [0u8; 4096];
    assert_eq!(view(&r, 19, &mut buf), Err(BuildError::Opts));
    assert_eq!(view(&r, 40, &mut buf[..10]), Err(BuildError::NoRoom));
}

#[test]
fn build_refusals() {
    let mut buf = [0u8; 2048];
    let r = rg();
    for g in [0u8, 4, 6, 11] {
        assert_eq!(
            build(
                &r,
                BuildOpts {
                    groups_per_line: g,
                    ..BuildOpts::default()
                },
                &mut buf
            ),
            Err(BuildError::Opts)
        );
    }
    let n = match build(&r, BuildOpts::default(), &mut buf) {
        Ok(n) => n,
        Err(e) => panic!("{e:?}"),
    };
    assert_eq!(
        build(&r, BuildOpts::default(), &mut buf[..n - 1]),
        Err(BuildError::NoRoom)
    );
    let mut t = rg();
    let too_long = "A ".repeat(TEXT_MAX);
    assert_eq!(
        t.set_text(too_long.as_bytes(), true),
        Err(TextError::TooLong)
    );
    assert_eq!(t, rg(), "unchanged after a refusal");
}

#[test]
fn junk_never_panics() {
    let good = b(&full(), BuildOpts::default()).into_bytes();
    let mut seed = 0x9E37_79B9_7F4A_7C15u64;
    let mut next = || {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        seed
    };
    let pieces: [&[u8]; 8] = [b"\n", b" ", b"BT", b"AR", b"HX", b"ARL", b"OP NOTE ", b"/"];
    for _ in 0..30_000 {
        let mut v = good.clone();
        for _ in 0..(next() % 6) {
            if v.is_empty() {
                break;
            }
            let i = (next() as usize) % v.len();
            match next() % 4 {
                0 => v[i] = next() as u8,
                1 => {
                    v.remove(i);
                }
                2 => {
                    let piece = pieces[(next() % 8) as usize];
                    for (k, c) in piece.iter().enumerate() {
                        v.insert(i + k, *c);
                    }
                }
                _ => v.truncate(i),
            }
        }
        let mut r = Radiogram::EMPTY;
        if let Ok(w) = parse(&v, &mut r) {
            // Whatever reads must build and read back the same.
            let mut buf = [0u8; 4096];
            let n = match build(&r, BuildOpts::default(), &mut buf) {
                Ok(n) => n,
                Err(e) => panic!("{e:?} {:?}", String::from_utf8_lossy(&v)),
            };
            let mut r2 = Radiogram::EMPTY;
            let w2 = parse(&buf[..n], &mut r2);
            assert_eq!(r2, r, "{:?}", String::from_utf8_lossy(&v));
            assert_eq!(
                w2.map(|w| w.0 & !Warnings::NO_AR),
                Ok(w.0 & !Warnings::NO_AR)
            );
        }
    }
    for len in 0..300 {
        let v: Vec<u8> = (0..len).map(|_| next() as u8).collect();
        let mut r = Radiogram::EMPTY;
        let _ = parse(&v, &mut r);
    }
}
