use presets::rpt::{add_nearest, from_found};
use presets::*;
use repeaters::{Filter, Nearest};

/// The US amateur bands the IC-705 tunes (Hz), for tests.
const US: [Limit; 11] = [
    Limit {
        lo_hz: 1_800_000,
        hi_hz: 2_000_000,
    },
    Limit {
        lo_hz: 3_500_000,
        hi_hz: 4_000_000,
    },
    Limit {
        lo_hz: 7_000_000,
        hi_hz: 7_300_000,
    },
    Limit {
        lo_hz: 10_100_000,
        hi_hz: 10_150_000,
    },
    Limit {
        lo_hz: 14_000_000,
        hi_hz: 14_350_000,
    },
    Limit {
        lo_hz: 18_068_000,
        hi_hz: 18_168_000,
    },
    Limit {
        lo_hz: 21_000_000,
        hi_hz: 21_450_000,
    },
    Limit {
        lo_hz: 28_000_000,
        hi_hz: 29_700_000,
    },
    Limit {
        lo_hz: 50_000_000,
        hi_hz: 54_000_000,
    },
    Limit {
        lo_hz: 144_000_000,
        hi_hz: 148_000_000,
    },
    Limit {
        lo_hz: 420_000_000,
        hi_hz: 450_000_000,
    },
];

/// A radio as the firmware holds it: tuning state plus the transmit state
/// a preset must never touch.
#[derive(Clone, Debug, PartialEq, Eq)]
struct Radio {
    hz: u32,
    mode: Option<Mode>,
    filter: u8,
    page: Option<Page>,
    settings: Vec<Setting>,
    calls: usize,
    // Transmit state, outside anything a preset can reach.
    tx_enable: bool,
    max_power_pct: u8,
    ptt: bool,
    rf_power_pct: u8,
}

impl Radio {
    fn new(tx_enable: bool) -> Self {
        Radio {
            hz: 0,
            mode: None,
            filter: 0,
            page: None,
            settings: Vec::new(),
            calls: 0,
            tx_enable,
            max_power_pct: 1,
            ptt: false,
            rf_power_pct: 50,
        }
    }
    fn tx(&self) -> (bool, u8, bool, u8) {
        (
            self.tx_enable,
            self.max_power_pct,
            self.ptt,
            self.rf_power_pct,
        )
    }
}

impl Target for Radio {
    fn tune(&mut self, hz: u32) {
        self.hz = hz;
        self.calls += 1;
    }
    fn set_mode(&mut self, mode: Mode) {
        self.mode = Some(mode);
        self.calls += 1;
    }
    fn set_filter(&mut self, filter: u8) {
        self.filter = filter;
        self.calls += 1;
    }
    fn set(&mut self, setting: Setting) {
        self.settings.push(setting);
        self.calls += 1;
    }
    fn open_page(&mut self, page: Page) {
        self.page = Some(page);
        self.calls += 1;
    }
}

fn write(p: &Preset) -> String {
    let mut buf = [0u8; MAX_LINE];
    let n = p.write(&mut buf).expect("fits a line");
    String::from_utf8(buf[..n].to_vec()).unwrap()
}

fn parse(s: &str) -> Result<Option<Preset>, LineError> {
    Preset::parse(s.as_bytes())
}

#[test]
fn defaults_load_check_and_round_trip() {
    let mut l: List<32> = List::new();
    l.load_defaults();
    assert_eq!(l.len(), DEFAULTS.len());
    assert_eq!(l.errors, 0);
    for p in l.iter() {
        assert!(p.check(&US).is_ok(), "{:?}", p);
        assert_eq!(parse(&write(p)), Ok(Some(*p)));
    }
    let aprs = l.get(l.find(b"2m aprs").unwrap()).unwrap();
    assert_eq!(aprs.freq_hz, 144_390_000);
    assert_eq!(aprs.mode, Mode::Fm);
    assert_eq!(aprs.page, Page::Aprs);
    assert_eq!(
        aprs.settings.aprs_path.unwrap().as_bytes(),
        b"WIDE1-1,WIDE2-1"
    );
    let ft8 = l.get(l.find(b"FT8 40m").unwrap()).unwrap();
    assert_eq!(
        (ft8.freq_hz, ft8.mode, ft8.page),
        (7_074_000, Mode::Usb, Page::Ft8)
    );
    let pota = l.get(0).unwrap();
    assert_eq!(
        (pota.mode, pota.page, pota.settings.cw_wpm),
        (Mode::Cw, Page::Pota, Some(20))
    );
}

#[test]
fn every_mode_and_page_round_trips_by_name_and_code() {
    for (i, m) in MODES.iter().enumerate() {
        assert_eq!(Mode::parse(m.name().as_bytes()), Some(*m));
        assert_eq!(Mode::parse(m.name().to_lowercase().as_bytes()), Some(*m));
        assert_eq!(Mode::from_code(i as u8), Some(*m));
        assert_eq!(*m as usize, i);
    }
    for (i, p) in PAGES.iter().enumerate() {
        assert_eq!(Page::parse(p.name().as_bytes()), Some(*p));
        assert_eq!(Page::from_code(i as u8), Some(*p));
    }
    assert_eq!(Mode::parse(b"CWR"), Some(Mode::CwR));
    assert_eq!(Mode::from_code(MODES.len() as u8), None);
    assert_eq!(Page::from_code(PAGES.len() as u8), None);
}

#[test]
fn reads_mhz_spaces_comments_and_crlf() {
    assert_eq!(parse(""), Ok(None));
    assert_eq!(parse("   "), Ok(None));
    assert_eq!(parse("# a comment;1;FM;1;MAIN"), Ok(None));
    let p = parse("  Rpt one ; 146.94 ; fm ; FIL2 ; main ; duplex=-600000 ; tone=100.0 \r")
        .unwrap()
        .unwrap();
    assert_eq!(p.name(), b"Rpt one");
    assert_eq!(p.freq_hz, 146_940_000);
    assert_eq!(p.filter, 2);
    assert_eq!(p.settings.duplex_hz, Some(-600_000));
    assert_eq!(p.settings.tone_dhz, Some(1000));
    // the MHz and Hz forms are the same preset
    let q = parse("Rpt one;146940000;FM;2;MAIN;tone=100;duplex=-600000")
        .unwrap()
        .unwrap();
    assert_eq!(p, q);
    assert_eq!(parse("x;0.000001;USB;1;MAIN").unwrap().unwrap().freq_hz, 1);
}

#[test]
fn each_line_error() {
    let long = format!("{};14074000;USB;1;FT8", "a".repeat(MAX_LINE));
    let cases: &[(&str, LineError)] = &[
        (&long, LineError::TooLong),
        ("only;three;fields", LineError::Fields),
        ("n;14074000;USB;1", LineError::Fields),
        (";14074000;USB;1;FT8", LineError::BadName),
        (
            "this name is far too long to keep;14074000;USB;1;FT8",
            LineError::BadName,
        ),
        ("n\u{e9};14074000;USB;1;FT8", LineError::BadName),
        ("n;14.0740001;USB;1;FT8", LineError::BadFreq),
        ("n;0;USB;1;FT8", LineError::BadFreq),
        ("n;1000000000;USB;1;FT8", LineError::BadFreq),
        ("n;14,074;USB;1;FT8", LineError::BadFreq),
        ("n;-14074000;USB;1;FT8", LineError::BadFreq),
        ("n;14074000;SSB;1;FT8", LineError::BadMode),
        ("n;14074000;USB;0;FT8", LineError::BadFilter),
        ("n;14074000;USB;4;FT8", LineError::BadFilter),
        ("n;14074000;USB;1;NOPE", LineError::BadPage),
        ("n;14074000;USB;1;FT8;ft8off", LineError::BadSetting),
        ("n;14074000;USB;1;FT8;=5", LineError::BadSetting),
        ("n;14074000;USB;1;FT8;ft8off=", LineError::BadSetting),
        ("n;14074000;USB;1;FT8;colour=red", LineError::UnknownSetting),
        ("n;14074000;USB;1;FT8;ft8off=99", LineError::BadValue),
        ("n;14074000;USB;1;FT8;ft8off=3001", LineError::BadValue),
        ("n;14074000;CW;1;KEYER;wpm=4", LineError::BadValue),
        ("n;14074000;CW;1;KEYER;wpm=61", LineError::BadValue),
        ("n;14074000;CW;1;KEYER;pitch=1001", LineError::BadValue),
        ("n;144390000;FM;1;APRS;path=WIDE1-16", LineError::BadValue),
        (
            "n;144390000;FM;1;APRS;path=WIDE1-1,,WIDE2-1",
            LineError::BadValue,
        ),
        (
            "n;144390000;FM;1;APRS;path=TOOLONGCALL",
            LineError::BadValue,
        ),
        (
            "n;144390000;FM;1;APRS;path=A,B,C,D,E,F,G,H,I",
            LineError::BadValue,
        ),
        ("n;146940000;FM;1;MAIN;duplex=0", LineError::BadValue),
        ("n;146940000;FM;1;MAIN;duplex=20000001", LineError::BadValue),
        ("n;146940000;FM;1;MAIN;tone=59.9", LineError::BadValue),
        ("n;146940000;FM;1;MAIN;tone=100.05", LineError::BadValue),
        ("n;146940000;FM;1;MAIN;dcs=089", LineError::BadValue),
        ("n;146940000;FM;1;MAIN;dcs=23", LineError::BadValue),
        ("n;146940000;FM;1;MAIN;dcs=000", LineError::BadValue),
        (
            "n;146940000;FM;1;MAIN;tone=100.0;tone=88.5",
            LineError::RepeatedSetting,
        ),
    ];
    for (line, want) in cases {
        assert_eq!(parse(line), Err(*want), "{line}");
    }
}

#[test]
fn transmit_keys_do_not_exist() {
    // Whatever a file says, a preset cannot carry transmit state.
    for kv in [
        "tx=on",
        "transmit=1",
        "ptt=1",
        "power=100",
        "maxpower=100",
        "txenable=1",
        "rfpower=50",
        "vox=on",
    ] {
        let line = format!("n;146520000;FM;1;MAIN;{kv}");
        assert_eq!(parse(&line), Err(LineError::UnknownSetting), "{kv}");
    }
}

#[test]
fn every_written_setting_round_trips() {
    let line = "All;446000000;FM;3;MAIN;ft8off=1200;wpm=35;pitch=700;path=wide1-1,WIDE2-2;duplex=+5000000;tone=88.5;dcs=023";
    let p = parse(line).unwrap().unwrap();
    let s = p.settings;
    assert_eq!(s.ft8_offset_hz, Some(1200));
    assert_eq!(s.cw_wpm, Some(35));
    assert_eq!(s.cw_pitch_hz, Some(700));
    assert_eq!(s.aprs_path.unwrap().as_bytes(), b"WIDE1-1,WIDE2-2");
    assert_eq!(s.duplex_hz, Some(5_000_000));
    assert_eq!(s.tone_dhz, Some(885));
    assert_eq!(s.dcs, Some(23));
    let w = write(&p);
    assert_eq!(
        w,
        "All;446000000;FM;3;MAIN;ft8off=1200;wpm=35;pitch=700;path=WIDE1-1,WIDE2-2;duplex=+5000000;tone=88.5;dcs=023"
    );
    assert_eq!(parse(&w), Ok(Some(p)));
    assert_eq!(s.iter().count(), 7);
    // a buffer too small is refused, never cut
    let mut small = [0u8; 20];
    assert_eq!(p.write(&mut small), None);
}

#[test]
fn refused_not_clamped() {
    let p = parse("Off band;14400000;USB;1;MAIN").unwrap().unwrap();
    let mut r = Radio::new(false);
    let before = r.clone();
    assert_eq!(p.apply(&US, &mut r), Err(Refused::OutOfBand));
    assert_eq!(r, before, "a refused preset touched the radio");
    assert_eq!(p.check(&[]), Err(Refused::NoLimits));
    // just inside the edge is fine, one hertz past it is not
    let edge = parse("Edge;14350000;USB;1;MAIN").unwrap().unwrap();
    assert!(edge.check(&US).is_ok());
    let past = parse("Past;14350001;USB;1;MAIN").unwrap().unwrap();
    assert_eq!(past.check(&US), Err(Refused::OutOfBand));
    // a repeater whose input falls outside the band
    let rpt = parse("Rpt;147990000;FM;1;MAIN;duplex=+600000")
        .unwrap()
        .unwrap();
    assert_eq!(rpt.check(&US), Err(Refused::InputOutOfBand));
    let mut r = Radio::new(false);
    assert_eq!(rpt.apply(&US, &mut r), Err(Refused::InputOutOfBand));
    assert_eq!(r.calls, 0);
}

#[test]
fn apply_tunes_sets_and_opens_the_page() {
    let p = parse("Rpt;146940000;FM;2;MAIN;duplex=-600000;tone=100.0")
        .unwrap()
        .unwrap();
    let mut r = Radio::new(false);
    p.apply(&US, &mut r).unwrap();
    assert_eq!(r.hz, 146_940_000);
    assert_eq!(r.mode, Some(Mode::Fm));
    assert_eq!(r.filter, 2);
    assert_eq!(r.page, Some(Page::Main));
    assert_eq!(
        r.settings,
        vec![Setting::DuplexHz(-600_000), Setting::ToneDhz(1000)]
    );
}

/// Small, fixed pseudo-random generator so the tests repeat.
struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
    fn below(&mut self, n: u64) -> u64 {
        self.next() % n
    }
}

fn random_preset(rng: &mut Rng, i: usize) -> Preset {
    let name = format!("P{i} {}", rng.below(1000));
    let mode = MODES[rng.below(MODES.len() as u64) as usize];
    let page = PAGES[rng.below(PAGES.len() as u64) as usize];
    let freq = 1 + rng.below(u64::from(MAX_HZ)) as u32;
    let mut p = Preset::new(name.as_bytes(), freq, mode, 1 + rng.below(3) as u8, page).unwrap();
    let s = &mut p.settings;
    if rng.below(2) == 0 {
        s.ft8_offset_hz = Some(100 + rng.below(2901) as u16);
    }
    if rng.below(2) == 0 {
        s.cw_wpm = Some(5 + rng.below(56) as u8);
    }
    if rng.below(2) == 0 {
        s.cw_pitch_hz = Some(300 + rng.below(701) as u16);
    }
    if rng.below(2) == 0 {
        let hops = 1 + rng.below(3);
        let path: Vec<String> = (0..hops)
            .map(|h| format!("WIDE{}-{}", h + 1, rng.below(16)))
            .collect();
        s.aprs_path = Path::parse(path.join(",").as_bytes());
        assert!(s.aprs_path.is_some());
    }
    if rng.below(2) == 0 {
        let d = 1 + rng.below(20_000_000) as i32;
        s.duplex_hz = Some(if rng.below(2) == 0 { d } else { -d });
    }
    if rng.below(2) == 0 {
        s.tone_dhz = Some(600 + rng.below(2001) as u16);
    }
    if rng.below(2) == 0 {
        let d = [rng.below(8), rng.below(8), 1 + rng.below(7)];
        s.dcs = Some((d[0] * 100 + d[1] * 10 + d[2]) as u16);
    }
    p
}

#[test]
fn random_presets_round_trip() {
    let mut rng = Rng(0x9e37_79b9_7f4a_7c15);
    for i in 0..20_000 {
        let p = random_preset(&mut rng, i);
        let w = write(&p);
        assert!(w.len() <= MAX_LINE);
        assert_eq!(parse(&w), Ok(Some(p)), "{w}");
    }
}

#[test]
fn fuzz_reader_never_panics_and_what_it_reads_round_trips() {
    let mut rng = Rng(12345);
    let seeds: Vec<String> = DEFAULTS
        .iter()
        .map(|s| s.to_string())
        .chain(["All;446000000;FM;3;MAIN;ft8off=1200;wpm=35;pitch=700;path=WIDE1-1;duplex=+5000000;tone=88.5;dcs=023".to_string()])
        .collect();
    let alphabet = b";=.,-+#0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcxyz \t\r\x00\xff";
    let mut read = 0;
    for _ in 0..200_000 {
        let mut line: Vec<u8> = if rng.below(4) == 0 {
            let n = rng.below(260) as usize;
            (0..n).map(|_| rng.next() as u8).collect()
        } else {
            seeds[rng.below(seeds.len() as u64) as usize]
                .as_bytes()
                .to_vec()
        };
        for _ in 0..1 + rng.below(4) {
            if line.is_empty() {
                break;
            }
            let at = rng.below(line.len() as u64) as usize;
            match rng.below(3) {
                0 => line[at] = alphabet[rng.below(alphabet.len() as u64) as usize],
                1 => {
                    line.remove(at);
                }
                _ => line.insert(at, alphabet[rng.below(alphabet.len() as u64) as usize]),
            }
        }
        if let Ok(Some(p)) = Preset::parse(&line) {
            read += 1;
            let w = write(&p);
            assert_eq!(parse(&w), Ok(Some(p)));
            // and applying it never reaches transmit state
            let mut r = Radio::new(false);
            let _ = p.apply(&US, &mut r);
            assert_eq!(r.tx(), (false, 1, false, 50));
        }
    }
    assert!(
        read > 1000,
        "the fuzz should also make many good lines ({read})"
    );
}

#[test]
fn applying_presets_never_changes_transmit_state() {
    let mut l: List<32> = List::new();
    l.load_defaults();
    let mut rng = Rng(777);
    let randoms: Vec<Preset> = (0..2000).map(|i| random_preset(&mut rng, i)).collect();
    let mut applied = 0;
    for tx_on in [false, true] {
        for p in l.iter().chain(randoms.iter()) {
            let mut r = Radio::new(tx_on);
            r.max_power_pct = 7;
            r.rf_power_pct = 33;
            let before = r.tx();
            let _ = p.apply(&US, &mut r);
            let all = [Limit {
                lo_hz: 0,
                hi_hz: u32::MAX,
            }];
            // passes unless a duplex offset puts the input below 0 Hz
            if p.apply(&all, &mut r).is_ok() {
                applied += 1;
            }
            assert_eq!(r.tx(), before);
        }
    }
    assert!(applied > 3500, "{applied}");
}

#[test]
fn list_keeps_errors_with_line_numbers_and_loads_the_rest() {
    let file = "# header\nGood;7074000;USB;1;FT8\nbad line\n\nGood;14074000;USB;1;FT8\nAlso good;14074000;USB;1;FT8\nx;1;USB;9;FT8\n";
    let mut l: List<4> = List::new();
    for line in file.lines() {
        let _ = l.load_line(line.as_bytes());
    }
    assert_eq!(l.len(), 2);
    assert_eq!(l.lines, 7);
    assert_eq!(l.errors, 3);
    let r: Vec<_> = l.reports().copied().collect();
    assert_eq!(
        r,
        vec![
            LineReport {
                line: 3,
                error: LineError::Fields
            },
            LineReport {
                line: 5,
                error: LineError::DuplicateName
            },
            LineReport {
                line: 7,
                error: LineError::BadFilter
            },
        ]
    );
    // full
    let mut l: List<2> = List::new();
    assert_eq!(l.load_line(b"a;1;USB;1;MAIN"), Ok(true));
    assert_eq!(l.load_line(b"b;1;USB;1;MAIN"), Ok(true));
    assert_eq!(l.load_line(b"c;1;USB;1;MAIN"), Err(LineError::Full));
    // many errors: the first eight are kept, all are counted
    let mut l: List<2> = List::new();
    for _ in 0..20 {
        let _ = l.load_line(b"junk");
    }
    assert_eq!(l.errors, 20);
    assert_eq!(l.reports().count(), KEPT_ERRORS);
}

#[test]
fn edit_remove_and_replace() {
    let mut l: List<8> = List::new();
    l.load_defaults();
    let n = l.len();
    let first = *l.get(0).unwrap();
    let second = *l.get(1).unwrap();
    assert!(l.remove(0));
    assert_eq!(l.len(), n - 1);
    assert_eq!(l.get(0), Some(&second));
    assert!(!l.remove(99));
    assert_eq!(l.replace(0, first), Ok(()));
    assert_eq!(l.get(0), Some(&first));
    let dup = *l.get(1).unwrap();
    assert_eq!(l.replace(0, dup), Err(LineError::DuplicateName));
    assert_eq!(
        l.replace(
            50,
            Preset::new(b"new", 1, Mode::Usb, 1, Page::Main).unwrap()
        ),
        Err(LineError::Fields)
    );
    assert_eq!(l.iter().count(), l.len());
}

#[test]
fn new_refuses_what_the_file_refuses() {
    assert!(Preset::new(b"", 1, Mode::Usb, 1, Page::Main).is_none());
    assert!(Preset::new(b"a;b", 1, Mode::Usb, 1, Page::Main).is_none());
    assert!(Preset::new(b"#x", 1, Mode::Usb, 1, Page::Main).is_none());
    assert!(Preset::new(b"ok", 0, Mode::Usb, 1, Page::Main).is_none());
    assert!(Preset::new(b"ok", 1, Mode::Usb, 0, Page::Main).is_none());
    assert!(Preset::new(b"ok", MAX_HZ + 1, Mode::Usb, 1, Page::Main).is_none());
}

fn nearest(lines: &[&str]) -> Nearest<16> {
    // made-up position and repeaters
    let mut n = Nearest::new(Filter {
        lat_e7: 420_000_000,
        lon_e7: -710_000_000,
        max_km: 0,
        bands: 0,
        modes: 0,
        ahead: None,
    });
    n.line(b"Frequency,Offset,Tone,DCS,Mode,Call,Name,Lat,Lon");
    for l in lines {
        n.line(l.as_bytes());
    }
    n
}

#[test]
fn nearest_repeaters_become_presets() {
    let n = nearest(&[
        "147.000,+0.600,,,FM,N0CALL,Far,42.50,-71.00",
        "146.940,-0.600,100.0,,FM,N0CALL,Near,42.01,-71.00",
        "442.500,+5.000,,023,FM,N1CALL,Mid,42.10,-71.00",
        "145.670,-0.600,,,DSTAR,N2CALL,DV,42.20,-71.00",
        "145.300,-0.600,,,FUNKY,N3CALL,Other,42.05,-71.00",
        "145.310,-0.600,,089,FM,N4CALL,Bad dcs,42.30,-71.00",
        "145.320,,,,FM,,No call,42.31,-71.00",
    ]);
    let mut l: List<16> = List::new();
    let added = add_nearest(&n, &mut l, 10);
    // the "other" mode and the one with no call are skipped
    assert_eq!(added, 5);
    let names: Vec<String> = l
        .iter()
        .map(|p| String::from_utf8(p.name().to_vec()).unwrap())
        .collect();
    assert_eq!(
        names,
        [
            "N0CALL 146.940",
            "N1CALL 442.500",
            "N2CALL 145.670",
            "N4CALL 145.310",
            "N0CALL 147.000"
        ]
    );
    let near = l.get(0).unwrap();
    assert_eq!(near.freq_hz, 146_940_000);
    assert_eq!(near.mode, Mode::Fm);
    assert_eq!(near.page, Page::Main);
    assert_eq!(near.settings.duplex_hz, Some(-600_000));
    assert_eq!(near.settings.tone_dhz, Some(1000));
    let uhf = l.get(1).unwrap();
    assert_eq!(
        (uhf.settings.duplex_hz, uhf.settings.dcs),
        (Some(5_000_000), Some(23))
    );
    let dv = l.get(2).unwrap();
    assert_eq!((dv.mode, dv.page), (Mode::Dv, Page::Dv));
    // a DCS code that is not octal is dropped, not passed on
    assert_eq!(l.get(3).unwrap().settings.dcs, None);
    for p in l.iter() {
        assert!(p.check(&US).is_ok());
        assert_eq!(parse(&write(p)), Ok(Some(*p)));
    }
    // max is honoured, and running it again adds no duplicates
    let mut l2: List<16> = List::new();
    assert_eq!(add_nearest(&n, &mut l2, 2), 2);
    assert_eq!(add_nearest(&n, &mut l2, 10), 3);
    assert_eq!(l2.len(), 5);
    assert!(from_found(n.get(0).unwrap()).is_some());
}
