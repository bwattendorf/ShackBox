//! TLE parsing: good sets, checksums, bad input, the card file.

use sat::time::days_from_civil;
use sat::tle::{checksum, CardFile, Entry, Tle, TleError};

// The ISS example set widely used to explain the format (Wikipedia,
// CelesTrak); its checksums are valid.
const L1: &str = "1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927";
const L2: &str = "2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537";

/// Replace the checksum digit so an edited line is still "valid".
fn fix(line: &str) -> String {
    let b = &line.as_bytes()[..68];
    format!("{}{}", &line[..68], checksum(b))
}

fn edit(line: &str, col: usize, s: &str) -> String {
    let mut l = line.to_string();
    l.replace_range(col..col + s.len(), s);
    l
}

#[test]
fn parses_the_example_set() {
    let t = Tle::parse(L1, L2).unwrap();
    assert_eq!(t.catalog, 25544);
    assert_eq!(t.epoch_year, 2008);
    assert!((t.epoch_day - 264.517_825_28).abs() < 1e-12);
    // Day 264 of 2008 (a leap year) is 20 September.
    let sept20 = f64::from(days_from_civil(2008, 9, 20));
    assert!((t.epoch_unix_days - (sept20 + 0.517_825_28)).abs() < 1e-9);
    assert!((t.ndot + 0.000_021_82).abs() < 1e-15);
    assert!((t.bstar + 0.116_06e-4).abs() < 1e-15);
    assert_eq!(t.nddot, 0.0);
    assert!((t.incl_deg - 51.6416).abs() < 1e-12);
    assert!((t.raan_deg - 247.4627).abs() < 1e-12);
    assert!((t.ecc - 0.000_670_3).abs() < 1e-15);
    assert!((t.argp_deg - 130.5360).abs() < 1e-12);
    assert!((t.mean_anomaly_deg - 325.0288).abs() < 1e-12);
    assert!((t.mean_motion - 15.721_253_91).abs() < 1e-12);
    assert_eq!(t.rev_number, 56353);
    assert_eq!(t.name_str(), "");
}

#[test]
fn checksum_of_the_example() {
    assert_eq!(checksum(&L1.as_bytes()[..68]), 7);
    assert_eq!(checksum(&L2.as_bytes()[..68]), 7);
}

#[test]
fn every_single_digit_change_is_caught() {
    // Changing any digit to any other digit changes the digit sum by 1..9,
    // so the check digit must catch it (or the field becomes bad).
    let mut n = 0;
    for (which, line) in [L1, L2].iter().enumerate() {
        for (i, c) in line.bytes().enumerate().take(68) {
            if !c.is_ascii_digit() {
                continue;
            }
            for d in b'0'..=b'9' {
                if d == c {
                    continue;
                }
                let mut b = line.as_bytes().to_vec();
                b[i] = d;
                let s = String::from_utf8(b).unwrap();
                let r = if which == 0 {
                    Tle::parse(&s, L2)
                } else {
                    Tle::parse(L1, &s)
                };
                assert!(
                    r.is_err(),
                    "line {} col {} -> {}",
                    which + 1,
                    i + 1,
                    d as char
                );
                n += 1;
            }
        }
    }
    // Both lines are mostly digits: well over 80 of them in all.
    assert!(n >= 9 * 80, "{n}");
}

#[test]
fn bad_input_is_refused_with_the_right_error() {
    assert_eq!(Tle::parse(L2, L1), Err(TleError::LineNumber));
    assert_eq!(Tle::parse(&L1[..60], L2), Err(TleError::TooShort));
    assert_eq!(Tle::parse(L1, &L2[..68]), Err(TleError::TooShort));
    assert_eq!(Tle::parse("", ""), Err(TleError::TooShort));
    // Different catalog numbers, checksums fixed.
    let other = fix(&edit(L2, 2, "25545"));
    assert_eq!(Tle::parse(L1, &other), Err(TleError::CatalogMismatch));
    // Out-of-range values, checksums fixed.
    assert_eq!(
        Tle::parse(L1, &fix(&edit(L2, 8, "190.0000"))),
        Err(TleError::OutOfRange)
    );
    assert_eq!(
        Tle::parse(L1, &fix(&edit(L2, 52, "00.00000000"))),
        Err(TleError::OutOfRange)
    );
    assert_eq!(
        Tle::parse(L1, &fix(&edit(L2, 17, "361.0000"))),
        Err(TleError::OutOfRange)
    );
    assert_eq!(
        Tle::parse(&fix(&edit(L1, 20, "400.51782528")), L2),
        Err(TleError::OutOfRange)
    );
    // Letters where numbers belong.
    assert_eq!(
        Tle::parse(L1, &fix(&edit(L2, 8, " 51.64x6"))),
        Err(TleError::BadField)
    );
    assert_eq!(
        Tle::parse(&fix(&edit(L1, 53, "-1160x-4")), L2),
        Err(TleError::BadField)
    );
    assert_eq!(
        Tle::parse(L1, &fix(&edit(L2, 26, "00067a3"))),
        Err(TleError::BadField)
    );
    // Not ASCII.
    let mut na = L2.to_string();
    na.replace_range(9..10, "é");
    assert_eq!(Tle::parse(L1, &na), Err(TleError::NotAscii));
    // A non-digit check character.
    assert!(Tle::parse(&format!("{}X", &L1[..68]), L2).is_err());
}

#[test]
fn trailing_cr_and_spaces_are_fine() {
    let t = Tle::parse(&format!("{L1}\r"), &format!("{L2}  \r\n")).unwrap();
    assert_eq!(t.catalog, 25544);
}

#[test]
fn alpha5_catalog_numbers() {
    for (s, v) in [
        ("A0000", 100000),
        ("H9999", 179999),
        ("J0000", 180000),
        ("P0001", 230001),
        ("Z9999", 339999),
    ] {
        let a = fix(&edit(L1, 2, s));
        let b = fix(&edit(L2, 2, s));
        assert_eq!(Tle::parse(&a, &b).unwrap().catalog, v, "{s}");
    }
    for s in ["I0000", "O0000"] {
        let a = fix(&edit(L1, 2, s));
        let b = fix(&edit(L2, 2, s));
        assert_eq!(Tle::parse(&a, &b), Err(TleError::BadField), "{s}");
    }
}

#[test]
fn two_digit_years() {
    let y57 = fix(&edit(L1, 18, "57"));
    assert_eq!(Tle::parse(&y57, L2).unwrap().epoch_year, 1957);
    let y56 = fix(&edit(L1, 18, "56"));
    assert_eq!(Tle::parse(&y56, L2).unwrap().epoch_year, 2056);
    let y00 = fix(&edit(L1, 18, "00"));
    let t = Tle::parse(&y00, L2).unwrap();
    assert_eq!(t.epoch_year, 2000);
    assert!((t.epoch_unix_days - (10957.0 + 263.517_825_28)).abs() < 1e-9);
}

#[test]
fn card_file_with_names_comments_and_a_broken_set() {
    let bad2 = format!("{}0", &L2[..68]); // wrong checksum
    let text = format!(
        "# my satellites\r\nISS (ZARYA)\r\n{L1}\r\n{L2}\r\n\r\n0 SECOND ONE\n{L1}\n{bad2}\n{L1}\n{L2}\nDANGLING NAME\n"
    );
    let v: Vec<Entry> = CardFile::new(&text).collect();
    assert_eq!(v.len(), 4, "{v:?}");
    match &v[0] {
        Entry::Ok(t) => assert_eq!(t.name_str(), "ISS (ZARYA)"),
        e => panic!("{e:?}"),
    }
    assert_eq!(
        v[1],
        Entry::Err {
            line: 7,
            error: TleError::Checksum
        }
    );
    match &v[2] {
        Entry::Ok(t) => assert_eq!(t.name_str(), ""),
        e => panic!("{e:?}"),
    }
    assert!(matches!(
        v[3],
        Entry::Err {
            line: 11,
            error: TleError::LineNumber
        }
    ));
}

#[test]
fn card_file_long_names_are_cut() {
    let text = format!("A VERY LONG SATELLITE NAME THAT GOES ON\n{L1}\n{L2}\n");
    let v: Vec<Entry> = CardFile::new(&text).collect();
    match &v[0] {
        Entry::Ok(t) => assert_eq!(t.name_str(), "A VERY LONG SATELLITE NA"),
        e => panic!("{e:?}"),
    }
}

#[test]
fn card_file_stray_line_two() {
    let text = format!("{L2}\n{L1}\n{L2}\n");
    let v: Vec<Entry> = CardFile::new(&text).collect();
    assert_eq!(
        v[0],
        Entry::Err {
            line: 1,
            error: TleError::LineNumber
        }
    );
    assert!(matches!(v[1], Entry::Ok(_)));
}

#[test]
fn a_broken_entry_does_not_swallow_the_next() {
    // A name with a cut-off line 1, then a good named set; a stray name,
    // then a good unnamed set.
    let text = format!("BROKEN\n1 2\nGOOD\n{L1}\n{L2}\nSTRAY\nNAME2\n{L1}\n{L2}\n");
    let v: Vec<Entry> = CardFile::new(&text).collect();
    let ok: Vec<&str> = v
        .iter()
        .filter_map(|e| match e {
            Entry::Ok(t) => Some(t.name_str()),
            _ => None,
        })
        .collect();
    assert_eq!(ok, ["GOOD", "NAME2"], "{v:?}");
    assert_eq!(
        v[0],
        Entry::Err {
            line: 2,
            error: TleError::LineNumber
        }
    );
}
