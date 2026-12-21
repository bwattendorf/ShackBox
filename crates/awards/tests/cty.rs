//! The Country Files `cty.csv` reader. The text below is written for
//! these tests in that file's layout (made up: approximate prefixes and
//! positions, "Testland" 900 invented); no line of the real file is copied.

use awards::table::{Entity, Key, LookupError, PrefixTable, TableErrorKind};

const CTY: &str = "\
K,United States,291,NA,5,8,37.53,91.67,5.0,AA AB K N W W6(3)[6] K6(3)[6] =W1AW(5)[8] =N0CALL(4);
KL,Alaska,6,NA,1,1,61.40,148.87,9.0,AL KL =KL7XYZ/W1(5);
VE,Canada,1,NA,5,9,44.35,78.75,5.0,VA VE VO VY VY0(2)[4] =VE3XYZ<45.0/75.0>~5.0~;
G,England,223,EU,14,27,52.77,1.47,0.0,2E G M =GB2XX{EU};
*IG9,African Italy,248,AF,33,37,35.67,-12.67,-1.0,IG9 IH9;
I,Italy,248,EU,15,28,42.82,-12.58,-1.0,I;

9Z,Testland,900,AF,35,47,0.00,0.00,0.0,9Z =9Z9ZZ(36)[48];
";

fn load(
    text: &'static str,
    exact: bool,
) -> Result<PrefixTable<'static>, awards::table::TableError> {
    let (e, k) = PrefixTable::count_cty_csv(text.as_bytes(), exact);
    let ents: &'static mut [Entity] = Box::leak(vec![Entity::default(); e].into_boxed_slice());
    let keys: &'static mut [Key] = Box::leak(vec![Key::default(); k].into_boxed_slice());
    PrefixTable::load_cty_csv(text.as_bytes(), ents, keys, exact)
}

#[test]
fn counts() {
    assert_eq!(PrefixTable::count_cty_csv(CTY.as_bytes(), true), (7, 27));
    assert_eq!(PrefixTable::count_cty_csv(CTY.as_bytes(), false), (7, 21));
}

#[test]
fn lookups() {
    let t = load(CTY, true).unwrap();
    assert_eq!(t.entities(), 7);
    assert_eq!(t.keys(), 27);
    let r = t.lookup(b"K1ABC").unwrap();
    assert_eq!((r.dxcc, r.cq, r.itu, &r.cont), (291, 5, 8, b"NA"));
    assert_eq!(t.name(r.entity as usize), b"United States");
    // Prefix zone overrides.
    let r = t.lookup(b"W6ABC").unwrap();
    assert_eq!((r.dxcc, r.cq, r.itu), (291, 3, 6));
    // Longest prefix: VY0 beats VY.
    let r = t.lookup(b"VY0ABC").unwrap();
    assert_eq!((r.dxcc, r.cq, r.itu), (1, 2, 4));
    assert_eq!(t.lookup(b"VY2ABC").unwrap().cq, 5);
    // Whole calls, with their overrides; other markers read past.
    let r = t.lookup(b"N0CALL").unwrap();
    assert_eq!((r.dxcc, r.cq), (291, 4));
    assert_eq!(t.lookup(b"VE3XYZ").unwrap().dxcc, 1);
    assert_eq!(t.lookup(b"GB2XX").unwrap().dxcc, 223);
    let r = t.lookup(b"KL7XYZ/W1").unwrap();
    assert_eq!((r.dxcc, r.cq), (6, 5));
    let r = t.lookup(b"9Z9ZZ").unwrap();
    assert_eq!((r.dxcc, r.cq, r.itu), (900, 36, 48));
    assert_eq!(t.lookup(b"9Z1AA").unwrap().cq, 35);
    // WAE-only line: its DXCC parent's code, its own continent and zone.
    let r = t.lookup(b"IG9ABC").unwrap();
    assert_eq!((r.dxcc, &r.cont, r.cq), (248, b"AF", 33));
    assert_eq!(t.lookup(b"I1ABC").unwrap().cont, *b"EU");
    // Not in the table.
    assert_eq!(t.lookup(b"ZS1ABC"), Err(LookupError::NotFound));
    assert_eq!(t.lookup(b"K1ABC/MM"), Err(LookupError::Maritime));
    // Portable forms go through the same call rules as the own format.
    assert_eq!(t.lookup(b"VE3/K1ABC").unwrap().dxcc, 1);
    assert_eq!(t.by_dxcc(248), Some(4));
}

#[test]
fn prefixes_only() {
    let t = load(CTY, false).unwrap();
    assert_eq!(t.keys(), 21);
    // The whole-call entries are gone: their prefixes answer instead.
    let r = t.lookup(b"9Z9ZZ").unwrap();
    assert_eq!((r.dxcc, r.cq), (900, 35));
    assert_eq!(t.lookup(b"N0CALL").unwrap().cq, 5);
    assert_eq!(t.lookup(b"GB2XX").unwrap().dxcc, 223);
}

#[test]
fn errors_with_lines() {
    let cases: &[(&'static str, u32, TableErrorKind)] = &[
        ("K,USA,291,NA,5,8,0,0,0,K\n", 1, TableErrorKind::UnknownLine), // no ';'
        ("\nK,USA,291,NA,5,8,0,0;\n", 2, TableErrorKind::UnknownLine),  // few fields
        ("K,USA,x,NA,5,8,0,0,0,K;\n", 1, TableErrorKind::BadEntity),
        ("K,USA,291,XX,5,8,0,0,0,K;\n", 1, TableErrorKind::BadEntity),
        ("K,USA,291,NA,41,8,0,0,0,K;\n", 1, TableErrorKind::BadEntity),
        ("K,USA,291,NA,0,8,0,0,0,K;\n", 1, TableErrorKind::BadEntity),
        ("K,USA,291,NA,5,91,0,0,0,K;\n", 1, TableErrorKind::BadEntity),
        ("K,USA,291,NA,5,8,0,0,0,K(41);\n", 1, TableErrorKind::BadKey),
        ("K,USA,291,NA,5,8,0,0,0,K[x];\n", 1, TableErrorKind::BadKey),
        ("K,USA,291,NA,5,8,0,0,0,K(5;\n", 1, TableErrorKind::BadKey),
        ("K,USA,291,NA,5,8,0,0,0,K-1;\n", 1, TableErrorKind::BadKey),
        ("K,USA,291,NA,5,8,0,0,0,=;\n", 1, TableErrorKind::BadKey),
        ("K,USA,291,NA,5,8,0,0,0,K)5(;\n", 1, TableErrorKind::BadKey),
    ];
    for (text, line, kind) in cases {
        let e = load(text, true)
            .err()
            .unwrap_or_else(|| panic!("{text:?} loaded"));
        assert_eq!((e.line, e.kind), (*line, *kind), "{text:?}");
    }
}

#[test]
fn too_small_arrays() {
    let (e, k) = PrefixTable::count_cty_csv(CTY.as_bytes(), true);
    let mut ents = vec![Entity::default(); e];
    let mut keys = vec![Key::default(); k - 1];
    let r = PrefixTable::load_cty_csv(CTY.as_bytes(), &mut ents, &mut keys, true);
    assert_eq!(r.err().map(|e| e.kind), Some(TableErrorKind::TooMany));
    let mut ents = vec![Entity::default(); e - 1];
    let mut keys = vec![Key::default(); k];
    let r = PrefixTable::load_cty_csv(CTY.as_bytes(), &mut ents, &mut keys, true);
    assert_eq!(r.err().map(|e| e.kind), Some(TableErrorKind::TooMany));
}

#[test]
fn crlf_and_trailing_space() {
    let text: &'static str = "K,USA,291,NA,5,8,0,0,0,K W ;  \r\nVE,Canada,1,NA,5,9,0,0,0,VE;\r\n";
    let t = load(text, true).unwrap();
    assert_eq!(t.lookup(b"W1ABC").unwrap().dxcc, 291);
    assert_eq!(t.lookup(b"VE1ABC").unwrap().dxcc, 1);
}

/// Random edits of the test text: never a panic, and whatever loads
/// answers lookups without one.
#[test]
fn fuzz() {
    let mut seed = 0x1234_5678u32;
    let mut rnd = move || {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        seed
    };
    let alphabet = b"KW0129=;,()[]<>{}~/ \n\rAZ*";
    let mut loaded = 0;
    for _ in 0..5000 {
        let mut t = CTY.as_bytes().to_vec();
        for _ in 0..(rnd() % 6 + 1) {
            let i = rnd() as usize % t.len();
            match rnd() % 3 {
                0 => t[i] = alphabet[rnd() as usize % alphabet.len()],
                1 => {
                    t.remove(i);
                }
                _ => t.insert(i, alphabet[rnd() as usize % alphabet.len()]),
            }
        }
        let text: &'static [u8] = Box::leak(t.into_boxed_slice());
        for exact in [true, false] {
            let (e, k) = PrefixTable::count_cty_csv(text, exact);
            let ents: &'static mut [Entity] =
                Box::leak(vec![Entity::default(); e].into_boxed_slice());
            let keys: &'static mut [Key] = Box::leak(vec![Key::default(); k].into_boxed_slice());
            if let Ok(tab) = PrefixTable::load_cty_csv(text, ents, keys, exact) {
                loaded += 1;
                for c in [&b"K1ABC"[..], b"VY0AA", b"9Z9ZZ", b"IG9X", b"W6/K1ABC"] {
                    let _ = tab.lookup(c);
                }
                for i in 0..tab.entities() {
                    let _ = tab.name(i);
                }
            }
        }
    }
    assert!(loaded > 100, "only {loaded} loaded");
}

/// The real file, used in place and never committed: set SBX_CTY_CSV to
/// a cty.csv from country-files.com and run with --ignored.
#[test]
#[ignore]
fn real_file() {
    let Ok(path) = std::env::var("SBX_CTY_CSV") else {
        eprintln!("SBX_CTY_CSV not set");
        return;
    };
    let text: &'static [u8] = Box::leak(std::fs::read(path).unwrap().into_boxed_slice());
    for exact in [true, false] {
        let (e, k) = PrefixTable::count_cty_csv(text, exact);
        let ents: &'static mut [Entity] = Box::leak(vec![Entity::default(); e].into_boxed_slice());
        let keys: &'static mut [Key] = Box::leak(vec![Key::default(); k].into_boxed_slice());
        let t = PrefixTable::load_cty_csv(text, ents, keys, exact).unwrap();
        eprintln!("exact={exact}: {e} entities, {k} keys");
        // Every non-zero code is an ADIF entity; every current entity has
        // at least one line.
        for i in 0..t.entities() {
            let d = t.entity(i).unwrap().dxcc;
            assert!(awards::entities::get(d).is_some(), "code {d} not in ADIF");
        }
        let missing: Vec<u16> = awards::entities::current()
            .map(|e| e.code)
            .filter(|c| t.by_dxcc(*c).is_none())
            .collect();
        eprintln!("current entities without a line: {missing:?}");
        assert!(missing.is_empty());
        for (call, dxcc) in [
            ("W1BAW", 291),
            ("VE3ABC", 1),
            ("G4ABC", 223),
            ("JA1ABC", 339),
            ("KH6ABC", 110),
            ("KL7ABC", 6),
        ] {
            assert_eq!(t.lookup(call.as_bytes()).unwrap().dxcc, dxcc, "{call}");
        }
    }
}
