//! The card file js8jsc writes, read back by `js8::jsc`: a small made-up
//! dictionary in JS8Core's source layout, and (ignored) JS8Core's own.

use js8::jsc::{self, Dict};
use js8::text::Text;

/// A `jsc_map.cpp.inc` holding `words`, laid out as JS8Core's.
fn source(words: &[&str]) -> String {
    let mut s = String::from("// made-up test dictionary\nchar const JSC_TEXT[] = {\n");
    let mut offsets = vec![0u32];
    for w in words {
        for b in w.bytes() {
            s += &format!("  {b},\n");
        }
        offsets.push(offsets.last().unwrap() + w.len() as u32);
    }
    s += "};\n\nstd::uint32_t const JSC_OFFSETS[] = {\n";
    for (i, o) in offsets.iter().enumerate() {
        s += &format!("  {o},  // {i}\n");
    }
    s + "};\n"
}

const WORDS: [&str; 12] = [
    "E", "THE", "T", "A", "HELLO", " ", "WORLD", "HE", "LL", "O", "W", "R",
];

fn file() -> Vec<u8> {
    js8jsc::parse(&source(&WORDS)).unwrap().file().unwrap()
}

#[test]
fn the_file_opens_and_gives_each_word() {
    let f = file();
    let mut d = Dict::open(&f[..]).expect("opens");
    assert_eq!(d.len(), WORDS.len() as u32);
    assert_eq!(d.max_len(), 5);
    let mut buf = [0u8; jsc::MAX_WORD];
    for (i, w) in WORDS.iter().enumerate() {
        let n = d.word(i as u32, &mut buf).unwrap();
        assert_eq!(&buf[..n], w.as_bytes());
    }
    assert_eq!(d.word(WORDS.len() as u32, &mut buf), None);
}

#[test]
fn lookup_takes_the_longest_word_at_the_start() {
    let f = file();
    let mut d = Dict::open(&f[..]).unwrap();
    assert_eq!(d.lookup(b"HELLO"), Some((4, 5)));
    assert_eq!(d.lookup(b"HELP"), Some((7, 2)));
    assert_eq!(d.lookup(b"THERE"), Some((1, 3)));
    assert_eq!(d.lookup(b"QQ"), None);
}

#[test]
fn text_round_trips_through_the_code() {
    let f = file();
    let mut d = Dict::open(&f[..]).unwrap();
    for text in [
        "HELLO WORLD",
        "THE WORLD",
        "HELL",
        "A  E",
        "WORLD HELLO THE",
    ] {
        let mut bits = Vec::new();
        let mut covered = 0;
        jsc::compress(&mut d, text.as_bytes(), |c, n| {
            for i in (0..c.len).rev() {
                bits.push((c.bits >> i) & 1 == 1);
            }
            covered += n;
            true
        });
        assert_eq!(covered, text.len(), "{text}");
        let mut out: Text<64> = Text::new();
        jsc::decompress(&mut d, bits.len(), |i| bits[i], &mut out).unwrap();
        assert_eq!(out.as_str().trim_end(), text, "{text}");
    }
}

#[test]
fn broken_files_are_refused() {
    let f = file();
    assert!(Dict::open(&f[..40]).is_none());
    let mut bad = f.clone();
    bad[0] = b'X';
    assert!(Dict::open(&bad[..]).is_none());
    let mut bad = f.clone();
    bad[12] ^= 1; // the text length no longer matches the offsets
    assert!(Dict::open(&bad[..]).is_none());
    assert!(js8jsc::parse(
        "char const JSC_TEXT[] = { 65, };\nstd::uint32_t const JSC_OFFSETS[] = { 0, 2, };"
    )
    .is_err());
    assert!(js8jsc::parse(&source(&["A", ""])).unwrap().file().is_err());
    let long = "X".repeat(jsc::MAX_WORD + 1);
    assert!(js8jsc::parse(&source(&[&long])).unwrap().file().is_err());
}

/// JS8Core's dictionary: the digest its `verify_jsc_roundtrip` prints, and
/// every 9th word's code read back to the word (about 29000).
#[test]
#[ignore = "needs a JS8Core checkout (JS8CORE_DIR)"]
fn js8cores_dictionary_round_trips() {
    let dir = std::env::var("JS8CORE_DIR").expect("JS8CORE_DIR: a JS8Core checkout");
    let src = std::fs::read_to_string(format!("{dir}/src/protocol/jsc_map.cpp.inc")).unwrap();
    let t = js8jsc::parse(&src).unwrap();
    assert_eq!(t.count(), jsc::JS8CORE_COUNT);
    assert_eq!(t.digest(), jsc::JS8CORE_DIGEST);
    assert!(t.is_js8core());
    let f = t.file().unwrap();
    let mut d = Dict::open(&f[..]).unwrap();
    assert_eq!(d.digest(), jsc::JS8CORE_DIGEST);
    let mut buf = [0u8; jsc::MAX_WORD];
    let mut checked = 0;
    for i in (0..jsc::JS8CORE_COUNT).step_by(9) {
        let c = jsc::code(i, false);
        let mut got = None;
        jsc::decode_bits(
            c.len as usize,
            |k| (c.bits >> (c.len as usize - 1 - k)) & 1 == 1,
            d.len(),
            |w, _| {
                got = Some(w);
                true
            },
        )
        .unwrap();
        assert_eq!(got, Some(i));
        let n = d.word(i, &mut buf).unwrap();
        assert_eq!(&buf[..n], t.word(i));
        checked += 1;
    }
    assert!(checked > 29_000);
}
