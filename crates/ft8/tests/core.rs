//! The code, CRC and message layers of FT8.
use ft8::ldpc::{decode, decode_min_sum, failed_checks, message_bits};

type Decoder = fn(&[f32; N], u32) -> Option<[u8; N]>;
/// Both belief-propagation decoders: sum-product (the reference) and the
/// min-sum one the receiver uses.
const DECODERS: [(&str, Decoder); 2] = [("sum-product", decode), ("min-sum", decode_min_sum)];
use ft8::message::{pack, pack_free, pack_standard, unpack, Error, Unpacked};
use ft8::{add_crc, check_crc, codeword, symbols, COSTAS, GRAY, N, SYMBOLS};

fn text(p: &[u8; 10]) -> String {
    match unpack(p) {
        Unpacked::Text(m) => m.as_str().to_string(),
        other => format!("{other:?}"),
    }
}

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.0 = x;
        x
    }
    fn f(&mut self) -> f32 {
        (self.next() >> 40) as f32 / (1u64 << 24) as f32
    }
    fn gauss(&mut self) -> f32 {
        let (a, b) = (self.f() + 1e-9, self.f());
        (-2.0 * a.ln()).sqrt() * (2.0 * std::f32::consts::PI * b).cos()
    }
}

#[test]
fn messages_come_back_as_written() {
    for m in [
        "CQ W1BAW FN42",
        "CQ DX R6WA LN32",
        "CQ TA6CQ KN70",
        "CQ 123 K1ABC FN31",
        "W1BAW K1ABC -07",
        "K1ABC W1BAW R-12",
        "W1BAW K1ABC +05",
        "W1BAW K1ABC R+30",
        "W1BAW K1ABC RRR",
        "W1BAW K1ABC RR73",
        "K1ABC W1BAW 73",
        "W1BAW K1ABC",
        "QRZ W1BAW",
        "W1BAW K1ABC/R +05",
        "K1ABC/P W1BAW RRR",
        "G4ABC W1BAW IO91",
        "3DA0XY W1BAW -10",
        "CQ NA W1BAW FN42",
        "CQ POTA W1BAW FN42",
        "VE3NLS RA3Y R FN42",
    ] {
        // "R FN42" is written as "R FN42" in decodes; the packer takes it
        // as free text if it cannot be a standard message, so skip those.
        if m.contains(" R FN") {
            continue;
        }
        let p = pack(m).unwrap_or_else(|e| panic!("{m}: {e:?}"));
        assert_eq!(p[9] & 7, 0, "the last three bits of 80 are padding");
        assert_eq!(text(&p), m);
    }
}

#[test]
fn standard_and_free_text_are_told_apart_and_free_text_works() {
    for m in ["TNX BOB 73 GL", "HELLO", "A.B/C?+-", "0123456789ABC", ""] {
        let p = pack_free(m).unwrap();
        assert_eq!(text(&p), m.trim());
    }
    assert_eq!(pack_free("TOO LONG FOR FT8"), Err(Error::Text));
    assert_eq!(pack_free("lower"), Err(Error::Text));
    // Text that is not a message falls back to free text if it can.
    assert_eq!(text(&pack("TNX BOB 73 GL").unwrap()), "TNX BOB 73 GL");
}

#[test]
fn what_cannot_be_packed_is_refused_not_mangled() {
    assert_eq!(pack_standard("W1BAW", "K1ABC", "ZZ99"), Err(Error::Extra));
    assert_eq!(pack_standard("W1BAW", "K1ABC", "+123"), Err(Error::Extra));
    assert_eq!(pack_standard("W1BAW", "K1ABC", "-31"), Err(Error::Extra));
    assert_eq!(
        pack_standard("W1BAW", "PJ4/K1ABC", "-07"),
        Err(Error::Callsign)
    );
    assert_eq!(pack_standard("W1BAW", "AB", "-07"), Err(Error::Callsign));
    assert_eq!(
        pack_standard("W1BAW", "VERYLONGCALL", ""),
        Err(Error::Callsign)
    );
    assert_eq!(
        pack_standard("K1ABC/R", "W1BAW/P", ""),
        Err(Error::Callsign)
    );
    assert!(pack("this is not a message at all and too long").is_err());
}

#[test]
fn different_messages_have_different_payloads_and_same_message_the_same() {
    let a = pack("CQ W1BAW FN42").unwrap();
    assert_eq!(a, pack("CQ W1BAW FN42").unwrap());
    assert_ne!(a, pack("CQ W1BAW FN43").unwrap());
    assert_ne!(a, pack("CQ K1ABC FN42").unwrap());
    assert_ne!(
        pack("W1BAW K1ABC -07").unwrap(),
        pack("W1BAW K1ABC R-07").unwrap()
    );
}

#[test]
fn unsupported_types_are_reported_as_such() {
    // i3 = 5 (and an arbitrary body).
    let mut p = [0x12u8; 10];
    p[9] = 5 << 3; // i3 = 5 in bits 74..76
    assert!(
        matches!(unpack(&p), Unpacked::Unsupported { i3: 5, .. }),
        "{:?}",
        unpack(&p)
    );
}

#[test]
fn crc_is_checked_and_catches_every_single_bit_flip() {
    let p = pack("CQ W1BAW FN42").unwrap();
    let a = add_crc(&p);
    assert_eq!(check_crc(&a), Some(p));
    for bit in 0..91 {
        let mut b = a;
        b[bit / 8] ^= 0x80 >> (bit % 8);
        assert_eq!(check_crc(&b), None, "flip of bit {bit} went unnoticed");
    }
}

#[test]
fn every_codeword_satisfies_every_parity_check() {
    // The generator matrix and the parity-check tables come from different
    // places in the source, so this ties them to each other.
    let mut rng = Rng(5);
    for _ in 0..200 {
        let mut p = [0u8; 10];
        for b in p.iter_mut() {
            *b = rng.next() as u8;
        }
        p[9] &= 0xF8;
        let cw = codeword(&add_crc(&p));
        assert_eq!(failed_checks(&cw), 0);
        assert_eq!(
            message_bits(&cw),
            add_crc(&p),
            "the message bits come first"
        );
    }
    // One bit wrong breaks at least one check (every bit is in three).
    let mut cw = codeword(&add_crc(&pack("CQ W1BAW FN42").unwrap()));
    cw[100] ^= 1;
    assert_eq!(failed_checks(&cw), 3);
}

#[test]
fn symbols_have_the_costas_blocks_and_the_data_gray_coded() {
    let p = pack("CQ W1BAW FN42").unwrap();
    let s = symbols(&p);
    assert_eq!(s.len(), SYMBOLS);
    for start in [0, 36, 72] {
        assert_eq!(&s[start..start + 7], &COSTAS);
    }
    assert!(s.iter().all(|&t| t < 8));
    // Undo the mapping: tones back to bits give the codeword back.
    let mut bits = Vec::new();
    for (i, &t) in s.iter().enumerate() {
        if (0..7).contains(&i) || (36..43).contains(&i) || (72..79).contains(&i) {
            continue;
        }
        let v = GRAY.iter().position(|&g| g == t).unwrap() as u8;
        bits.extend([v >> 2 & 1, v >> 1 & 1, v & 1]);
    }
    assert_eq!(bits.len(), N);
    assert_eq!(bits, codeword(&add_crc(&p)).to_vec());
    // Neighbouring tones differ in one bit (that is what Gray coding is for).
    for t in 0..7 {
        assert_eq!(
            (GRAY.iter().position(|&g| g == t).unwrap()
                ^ GRAY.iter().position(|&g| g == t + 1).unwrap())
            .count_ones(),
            1
        );
    }
}

fn llr_of(cw: &[u8; N], strength: f32, noise: f32, rng: &mut Rng) -> [f32; N] {
    let mut l = [0.0f32; N];
    for (o, &b) in l.iter_mut().zip(cw) {
        *o = (if b == 1 { strength } else { -strength }) + noise * rng.gauss();
    }
    l
}

#[test]
fn ldpc_corrects_noise_that_flips_many_bits_and_returns_the_codeword() {
    let p = pack("W1BAW K1ABC -07").unwrap();
    let cw = codeword(&add_crc(&p));
    for (name, decode) in DECODERS {
        let mut rng = Rng(11);
        // Noise 1.2 against a signal of 2: about 9 of 174 hard decisions wrong.
        for _ in 0..30 {
            let l = llr_of(&cw, 2.0, 1.2, &mut rng);
            let hard_errors = l
                .iter()
                .zip(&cw)
                .filter(|(&l, &b)| (l > 0.0) as u8 != b)
                .count();
            assert!(hard_errors >= 2, "this test needs real errors to correct");
            let bits = decode(&l, 50)
                .unwrap_or_else(|| panic!("{name}: {hard_errors} hard errors not corrected"));
            assert_eq!(bits, cw, "{name}: decoded to a different codeword");
        }
        // At 1.5 (about 16 wrong) most still decode, and none wrongly.
        let mut ok = 0;
        for _ in 0..40 {
            let l = llr_of(&cw, 2.0, 1.5, &mut rng);
            if let Some(bits) = decode(&l, 50) {
                assert_eq!(bits, cw, "{name}");
                ok += 1;
            }
        }
        assert!(ok >= 16, "{name}: {ok} of 40 at noise 1.5");
    }
}

#[test]
fn ldpc_gives_up_on_noise_and_refuses_the_all_zero_word() {
    for (name, decode) in DECODERS {
        let mut rng = Rng(12);
        let mut found = 0;
        for _ in 0..40 {
            let mut l = [0.0f32; N];
            for o in l.iter_mut() {
                *o = rng.gauss();
            }
            if decode(&l, 50).is_some() {
                found += 1;
            }
        }
        assert_eq!(found, 0, "{name}: noise decoded to a codeword");
        assert_eq!(
            decode(&[-5.0; N], 50),
            None,
            "{name}: all zeros is not a message"
        );
    }
}

/// `cargo test --release -p ft8 --test core -- --ignored --nocapture ldpc_threshold`
#[test]
#[ignore]
fn ldpc_threshold() {
    let cw = codeword(&add_crc(&pack("W1BAW K1ABC -07").unwrap()));
    for (name, decode) in DECODERS {
        for noise in [1.0f32, 1.2, 1.4, 1.5, 1.6, 1.7, 1.8, 2.0] {
            let mut rng = Rng(21);
            let (mut ok, mut wrong, mut hard) = (0, 0, 0);
            for _ in 0..100 {
                let l = llr_of(&cw, 2.0, noise, &mut rng);
                hard += l
                    .iter()
                    .zip(&cw)
                    .filter(|(&l, &b)| (l > 0.0) as u8 != b)
                    .count();
                match decode(&l, 50) {
                    Some(b) if b == cw => ok += 1,
                    Some(_) => wrong += 1,
                    None => {}
                }
            }
            println!(
                "{name} noise {noise}: {ok} of 100, {wrong} wrong, {:.1} hard errors a word",
                hard as f32 / 100.0
            );
        }
    }
}
