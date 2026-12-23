//! APRS frequency spec (AFRS, WB4APR 2019): the examples in the spec,
//! through the real frame decoder and parser.

mod common;
use aprs::ax25::Frame;
use aprs::freq::*;
use aprs::parse::parse;
use common::frame_from_tnc2;

fn heard(tnc2: &str) -> Option<(FreqInfo, String)> {
    let bytes = frame_from_tnc2(tnc2);
    let f = Frame::decode(&bytes).unwrap();
    let p = parse(&f).unwrap();
    from_packet(&p).map(|(fi, src)| {
        let s = match src {
            Source::Comment => "comment".to_string(),
            Source::Object { name } => format!("object {}", String::from_utf8_lossy(name)),
            Source::Status => "status".to_string(),
            Source::QsyMessage { addressee, mode } => {
                format!("qsy {} {:?}", String::from_utf8_lossy(addressee), mode)
            }
        };
        (fi, s)
    })
}

fn c(text: &str) -> FreqInfo {
    from_comment(text.as_bytes()).unwrap_or_else(|| panic!("no frequency in {text:?}"))
}

#[test]
fn spec_comment_examples() {
    let f = c("146.52 MHz Enroute Alabama");
    assert_eq!((f.khz, f.tone, f.offset_khz), (146_520, Tone::None, None));
    assert_eq!(c("147.105MHz AARC Radio Club").khz, 147_105);
    let f = c("146.82 MHz T107 AARC Repeater");
    assert_eq!((f.khz, f.tone), (146_820, Tone::Ctcss(1072)));
    let f = c("146.835MHz C107 R25m AARC");
    assert_eq!(
        (f.tone, f.range),
        (
            Tone::Ctcss(1072),
            Some(Range {
                value: 25,
                km: false
            })
        )
    );
    let f = c("146.805MHz D256 R25k Repeater");
    assert_eq!(
        (f.tone, f.range),
        (
            Tone::Dcs(256),
            Some(Range {
                value: 25,
                km: true
            })
        )
    );
    let f = c("146.40 MHz T067 +100 Repeater");
    assert_eq!(
        (f.khz, f.tone, f.offset_khz),
        (146_400, Tone::Ctcss(670), Some(1000))
    );
    let f = c("442.440MHz T107 -500 Repeater");
    assert_eq!(f.offset_khz, Some(-5000));
    let f = c("145.50 MHz t077 Simplex");
    assert_eq!((f.tone, f.narrow), (Tone::Ctcss(770), true));
}

#[test]
fn optional_fields() {
    assert_eq!(c("146.940MHz Toff -000").tone, Tone::Off);
    assert_eq!(c("146.940MHz Toff -000").offset_khz, Some(0));
    assert_eq!(c("146.940MHz 1750 R10k").tone, Tone::Burst1750);
    let f = c("145.600MHz l750 -060");
    assert_eq!(
        (f.tone, f.narrow, f.offset_khz),
        (Tone::Burst1750, true, Some(-600))
    );
    assert_eq!(c("146.940MHz T079 +990").offset_khz, Some(9900));
    // Alternate receive frequency.
    let f = c("145.10 MHz 445.950rx T100");
    assert_eq!(
        (f.khz, f.rx_khz, f.tone),
        (145_100, Some(445_950), Tone::Ctcss(1000))
    );
    // Case-insensitive unit on receipt.
    assert_eq!(c("146.520mhz").khz, 146_520);
    assert_eq!(c("146.520MHZ").khz, 146_520);
    // Fields stop at the first word that is not one.
    let f = c("146.520MHz Simplex T100");
    assert_eq!(f.tone, Tone::None);
}

#[test]
fn every_whole_hertz_tone_maps_to_one_standard_tone() {
    for &t in CTCSS_DHZ.iter() {
        let txt = format!("146.520MHz T{:03}", t / 10);
        assert_eq!(c(&txt).tone, Tone::Ctcss(t), "{txt}");
    }
    let mut whole: Vec<u16> = CTCSS_DHZ.iter().map(|t| t / 10).collect();
    whole.dedup();
    assert_eq!(whole.len(), CTCSS_DHZ.len());
    // Not a standard tone: kept as sent.
    assert_eq!(c("146.520MHz T099").tone, Tone::Ctcss(990));
}

#[test]
fn data_extensions_and_delimiters() {
    for text in [
        "146.520MHz x",
        "088/036/146.520MHz x",
        "PHG5132/146.520MHz x",
        "DFS2360/146.520MHz x",
        "DFS2360 146.520MHz x",
        "088/036146.520MHz x",
        "PHG5132146.520MHz x",
        "RNG0050/146.520MHz x",
    ] {
        assert_eq!(c(text).khz, 146_520, "{text}");
    }
}

#[test]
fn microwaves() {
    assert_eq!(c("A96.000MHz").khz, 1_296_000);
    assert_eq!(c("B20.000MHz").khz, 2_320_000);
    assert_eq!(c("E51.000MHz").khz, 5_651_000);
    assert_eq!(c("J68.000MHz").khz, 10_368_000);
    assert_eq!(c("M48.000MHz").khz, 24_048_000);
    assert_eq!(c("O01.000MHz").khz, 24_201_000);
    assert_eq!(c("  1.296GHz").khz, 1_296_000);
    // Every example in the spec's table.
    for (s, mhz) in [
        ("A96", 1296),
        ("B20", 2320),
        ("C01", 2401),
        ("D01", 3401),
        ("E51", 5651),
        ("F60", 5760),
        ("G30", 5830),
        ("H01", 10101),
        ("I01", 10201),
        ("J68", 10368),
        ("K01", 10401),
        ("L01", 10501),
        ("M48", 24048),
        ("N01", 24101),
        ("O01", 24201),
    ] {
        assert_eq!(c(&format!("{s}.000MHz")).khz, mhz * 1000, "{s}");
    }
}

#[test]
fn dstar_formats() {
    let f = c("145.670MHz D-STAR comment");
    assert!(f.dstar && f.dstar_rpt.is_none());
    let f = c("145.670MHz D-STAR>W1ABC  B comment");
    assert_eq!(f.dstar_rpt, Some(*b"W1ABC  B"));
    let f = c("145.670MHz -060 D-STAR>W1ABC  B");
    assert_eq!((f.offset_khz, f.dstar), (Some(-600), true));
}

#[test]
fn not_frequencies() {
    for text in [
        "",
        "Hello",
        "146.52MHz",
        "146,520MHz",
        "146.5a0MHz",
        "Z96.000MHz",
        "146.520kHz",
        "1465.20MHz",
    ] {
        assert!(from_comment(text.as_bytes()).is_none(), "{text}");
    }
}

#[test]
fn position_packets() {
    let (f, s) =
        heard("W1ABC-9>APRS,WIDE2-1:!4903.50N/07201.75W>146.520MHz T100 R10m Enroute").unwrap();
    assert_eq!(
        (f.khz, f.tone, s.as_str()),
        (146_520, Tone::Ctcss(1000), "comment")
    );
    let (f, _) = heard("W1ABC-9>APRS:=4903.50N/07201.75W>088/036/146.940MHz T079 -060").unwrap();
    assert_eq!((f.khz, f.offset_khz), (146_940, Some(-600)));
    assert!(heard("W1ABC-9>APRS:!4903.50N/07201.75W>Just driving").is_none());
}

#[test]
fn frequency_objects() {
    // Name is the frequency; the comment starts with the tone.
    let (f, s) =
        heard("W1ABC>APRS:;146.94-ab*111111z4903.50N/07201.75WrT079 R25m NetTu9PM").unwrap();
    assert_eq!(s, "object 146.94-ab");
    assert_eq!(
        (f.khz, f.tone, f.range),
        (
            146_940,
            Tone::Ctcss(797),
            Some(Range {
                value: 25,
                km: false
            })
        )
    );
    let (f, _) = heard("W1ABC>APRS:;147.105xy*111111z4903.50N/07201.75WrT100 +060").unwrap();
    assert_eq!((f.khz, f.offset_khz), (147_105, Some(600)));
    // A frequency in the comment too: the receive side (crossband).
    let (f, _) = heard("W1ABC>APRS:;145.43-x *111111z4903.50N/07201.75Wr442.900MHz T100").unwrap();
    assert_eq!(
        (f.khz, f.rx_khz, f.tone),
        (145_430, Some(442_900), Tone::Ctcss(1000))
    );
    // EchoLink object: name is not a frequency; the comment has it.
    let (f, s) =
        heard("W1ABC>APRS:;EL-123456*111111z4903.  NE07201.  W0438.700MHz T100 R10m idle").unwrap();
    assert_eq!(s, "object EL-123456");
    assert_eq!((f.khz, f.tone), (438_700, Tone::Ctcss(1000)));
}

#[test]
fn status_and_qsy_messages() {
    let (f, s) = heard("W1ABC>APRS:>146.520MHz T100 monitoring").unwrap();
    assert_eq!((f.khz, s.as_str()), (146_520, "status"));
    let (f, _) = heard("W1ABC>APRS:>171810z147.330MHz T100").unwrap();
    assert_eq!(f.khz, 147_330);
    let (f, s) = heard("W1ABC>APRS::N0CALL-7 :QSY 146.550MHz! T100{12").unwrap();
    assert_eq!(
        (f.khz, f.tone, s.as_str()),
        (146_550, Tone::Ctcss(1000), "qsy N0CALL-7 Now")
    );
    let (_, s) = heard("W1ABC>APRS::N0CALL-7 :QSY 146.550MHz?").unwrap();
    assert_eq!(s, "qsy N0CALL-7 Ask");
    let (_, s) = heard("W1ABC>APRS::N0CALL-7 :QSY 146.550MHz.").unwrap();
    assert_eq!(s, "qsy N0CALL-7 Manual");
    assert!(heard("W1ABC>APRS::N0CALL-7 :meet on 146.550MHz").is_none());
}

#[test]
fn mic_e_kenwood_comment() {
    assert_eq!(
        c("]146.520MHz T100 R10m Ecolink node=").tone,
        Tone::Ctcss(1000)
    );
}

#[test]
fn random_bytes_never_panic() {
    let mut s: u64 = 99;
    for _ in 0..200_000 {
        let n = (s % 40) as usize;
        let mut b = vec![0u8; n];
        for x in b.iter_mut() {
            s = s
                .wrapping_mul(6364136223846793005)
                .wrapping_add(1442695040888963407);
            // Mostly characters that appear in frequencies.
            *x = b"0123456789. MHzGHTtCcDdRmk+-/rxAO>-STAR"[((s >> 33) % 39) as usize];
        }
        let _ = from_comment(&b);
        let _ = from_object_name(&b);
        let _ = qsy_message(&b);
    }
}
