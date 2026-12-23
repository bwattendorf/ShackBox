mod common;
use aprs::json::stations_json;
use aprs::parse::Position;
use aprs::stations::Table;

fn pos(
    lat: f64,
    lon: f64,
    table: u8,
    code: u8,
    knots: Option<f32>,
    course: Option<u16>,
) -> Position {
    Position {
        lat,
        lon,
        symbol_table: table,
        symbol_code: code,
        course,
        speed_knots: knots,
        altitude_ft: None,
    }
}

fn json(t: &Table, now: u32, own: Option<(i32, i32)>, cap: usize) -> String {
    let mut b = vec![0u8; cap];
    let n = stations_json(t, now, own, &mut b);
    String::from_utf8(b[..n].to_vec()).unwrap()
}

/// A small JSON reader for the test, so the output is checked as JSON and
/// not by string matching alone: returns the stations' "call" values and
/// panics on a syntax error.
fn parse(s: &str) -> Vec<(String, String)> {
    // Use the node-free route: a minimal recursive-descent parser.
    struct P<'a>(&'a [u8], usize);
    impl P<'_> {
        fn ws(&mut self) {
            while self.1 < self.0.len() && self.0[self.1].is_ascii_whitespace() {
                self.1 += 1;
            }
        }
        fn eat(&mut self, c: u8) {
            self.ws();
            assert_eq!(
                self.0.get(self.1),
                Some(&c),
                "expected {} at {}",
                c as char,
                self.1
            );
            self.1 += 1;
        }
        fn peek(&mut self) -> u8 {
            self.ws();
            self.0[self.1]
        }
        fn string(&mut self) -> String {
            self.eat(b'"');
            let mut o = String::new();
            loop {
                let c = self.0[self.1];
                self.1 += 1;
                match c {
                    b'"' => return o,
                    b'\\' => {
                        let e = self.0[self.1];
                        self.1 += 1;
                        match e {
                            b'"' | b'\\' => o.push(e as char),
                            b'u' => {
                                let h = std::str::from_utf8(&self.0[self.1..self.1 + 4]).unwrap();
                                self.1 += 4;
                                o.push(
                                    char::from_u32(u32::from_str_radix(h, 16).unwrap()).unwrap(),
                                );
                            }
                            _ => panic!("bad escape"),
                        }
                    }
                    c => {
                        assert!(c >= 0x20, "raw control character in a string");
                        o.push(c as char)
                    }
                }
            }
        }
        fn value(&mut self, path: &str, out: &mut Vec<(String, String)>) {
            match self.peek() {
                b'{' => {
                    self.eat(b'{');
                    if self.peek() == b'}' {
                        self.eat(b'}');
                        return;
                    }
                    loop {
                        let k = self.string();
                        self.eat(b':');
                        self.value(&format!("{path}.{k}"), out);
                        if self.peek() == b',' {
                            self.eat(b',');
                        } else {
                            break;
                        }
                    }
                    self.eat(b'}');
                }
                b'[' => {
                    self.eat(b'[');
                    if self.peek() == b']' {
                        self.eat(b']');
                        return;
                    }
                    loop {
                        self.value(&format!("{path}[]"), out);
                        if self.peek() == b',' {
                            self.eat(b',');
                        } else {
                            break;
                        }
                    }
                    self.eat(b']');
                }
                b'"' => {
                    let s = self.string();
                    out.push((path.to_string(), s));
                }
                _ => {
                    let st = self.1;
                    while self.1 < self.0.len() && !matches!(self.0[self.1], b',' | b'}' | b']') {
                        self.1 += 1;
                    }
                    out.push((
                        path.to_string(),
                        String::from_utf8_lossy(&self.0[st..self.1]).to_string(),
                    ));
                }
            }
        }
    }
    let mut p = P(s.as_bytes(), 0);
    let mut out = Vec::new();
    p.value("", &mut out);
    p.ws();
    assert_eq!(p.1, s.len(), "text after the JSON");
    out
}

fn get<'a>(v: &'a [(String, String)], k: &str) -> Vec<&'a str> {
    v.iter()
        .filter(|(p, _)| p == k)
        .map(|(_, s)| s.as_str())
        .collect()
}

#[test]
fn an_empty_table_is_a_valid_empty_list() {
    let s = json(&Table::new(), 77, None, 200);
    assert_eq!(s, r#"{"now":77,"stations":[]}"#);
    parse(&s);
}

#[test]
fn stations_come_out_as_valid_json_with_their_fields_newest_first() {
    let mut t = Table::new();
    t.update(
        b"W1AW",
        pos(41.714775, -72.727260, b'/', b'-', None, None),
        5000,
        false,
    );
    t.update(
        b"K1MOV-9",
        pos(-33.5, 151.25, b'/', b'>', Some(35.0), Some(90)),
        5090,
        false,
    );
    t.update(
        b"CAMP",
        pos(0.000001, -0.000001, b'\\', b'n', None, None),
        4000,
        true,
    );
    let s = json(&t, 5100, Some((42_123_456, -71_000_001)), 2000);
    let v = parse(&s);
    assert_eq!(get(&v, ".now"), ["5100"]);
    assert_eq!(get(&v, ".own.lat"), ["42.123456"]);
    assert_eq!(get(&v, ".own.lon"), ["-71.000001"]);
    // Newest first: the mover, then W1AW, then the object.
    assert_eq!(get(&v, ".stations[].call"), ["K1MOV-9", "W1AW", "CAMP"]);
    assert_eq!(
        get(&v, ".stations[].lat"),
        ["-33.500000", "41.714775", "0.000001"]
    );
    assert_eq!(
        get(&v, ".stations[].lon"),
        ["151.250000", "-72.727260", "-0.000001"]
    );
    assert_eq!(get(&v, ".stations[].sym"), ["/>", "/-", "\\n"]);
    assert_eq!(get(&v, ".stations[].age"), ["10", "100", "1100"]);
    assert_eq!(
        get(&v, ".stations[].spd"),
        ["350"],
        "only the mover has a speed"
    );
    assert_eq!(get(&v, ".stations[].crs"), ["90"]);
    assert_eq!(get(&v, ".stations[].obj"), ["false", "false", "true"]);
}

#[test]
fn awkward_characters_are_escaped() {
    let mut t = Table::new();
    t.update(b"A\"B\\C", pos(1.0, 2.0, b'/', b'"', None, None), 10, true);
    let s = json(&t, 10, None, 500);
    let v = parse(&s);
    assert_eq!(get(&v, ".stations[].call"), ["A\"B\\C"]);
    assert_eq!(get(&v, ".stations[].sym"), ["/\""]);
}

#[test]
fn a_small_buffer_gives_whole_stations_only_and_always_valid_json() {
    let mut t = Table::new();
    for i in 0..30u32 {
        let name = format!("W{}AAA", i % 10);
        let name = format!("{name}-{i}");
        t.update(
            name.as_bytes(),
            pos(
                40.0 + i as f64 * 0.01,
                -70.0,
                b'/',
                b'>',
                Some(i as f32),
                Some(1 + i as u16),
            ),
            1000 + i,
            false,
        );
    }
    let full = json(&t, 2000, Some((40_000_000, -70_000_000)), 10_000);
    let all = get(&parse(&full), ".stations[].call").len();
    assert_eq!(all, 30);
    let mut last = 0;
    for cap in 0..full.len() + 10 {
        let s = json(&t, 2000, Some((40_000_000, -70_000_000)), cap);
        if s.is_empty() {
            continue;
        }
        assert!(s.len() <= cap, "cap {cap}: wrote {}", s.len());
        let n = get(&parse(&s), ".stations[].call").len();
        assert!(n >= last, "more room never gives fewer stations");
        last = n;
        // The newest are the ones kept.
        let calls = get(&parse(&s), ".stations[].call")
            .iter()
            .map(|c| c.to_string())
            .collect::<Vec<_>>();
        let all_calls = get(&parse(&full), ".stations[].call")
            .iter()
            .map(|c| c.to_string())
            .collect::<Vec<_>>();
        assert_eq!(&calls[..], &all_calls[..calls.len()]);
    }
    assert_eq!(last, 30);
    assert_eq!(
        json(&t, 2000, None, 5),
        "",
        "no room even for the empty list"
    );
}

#[test]
fn comments_from_real_packets_are_kept_cleaned_and_escaped() {
    use aprs::ax25::Frame;
    let mut t = Table::new();
    for (i, tnc2) in [
        "W1AW>APRS:!4903.50N/07201.75W-Home \"quoted\" \\ station",
        "K1MOV-9>APRS:!4200.00N/07100.00W>088/035Mobile unit",
        "NOCMT>APRS:!4100.00N/07000.00W-",
    ]
    .iter()
    .enumerate()
    {
        let b = common::frame_from_tnc2(tnc2);
        t.heard(&Frame::decode(&b).unwrap(), 100 + i as u32);
    }
    let v = parse(&json(&t, 200, None, 4000));
    let calls = get(&v, ".stations[].call");
    assert_eq!(calls, ["NOCMT", "K1MOV-9", "W1AW"]);
    assert_eq!(
        get(&v, ".stations[].cmt"),
        ["Mobile unit", "Home \"quoted\" \\ station"],
        "none for the station that sent no comment"
    );
}

#[test]
fn a_long_comment_is_cut_and_non_printable_bytes_are_dropped() {
    let mut t = Table::new();
    let long: Vec<u8> = (0..100u8)
        .map(|i| if i % 10 == 9 { 0x01 } else { b'a' + i % 26 })
        .collect();
    t.update_with_comment(
        b"LONG",
        pos(1.0, 2.0, b'/', b'>', None, None),
        5,
        false,
        &long,
    );
    let c = t.nth(0).unwrap().comment().to_vec();
    assert_eq!(c.len(), aprs::stations::COMMENT_MAX);
    assert!(c.iter().all(|b| (0x20..0x7F).contains(b)));
    parse(&json(&t, 10, None, 1000));
    // A newer packet replaces the comment.
    t.update_with_comment(
        b"LONG",
        pos(1.0, 2.0, b'/', b'>', None, None),
        6,
        false,
        b"new",
    );
    assert_eq!(t.nth(0).unwrap().comment(), b"new");
}
