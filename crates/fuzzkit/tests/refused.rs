//! Garbage must not pass a check value: random bytes of the right size
//! shaped like the real thing (right magic and length where there is one)
//! are refused by the CRC or signature, with the rate the check's width
//! allows.
#![allow(clippy::unwrap_used)]

use fuzzkit::Rng;

/// Random bytes, `n` of them, starting with `head`.
fn junk(rng: &mut Rng, n: usize, head: &[u8]) -> Vec<u8> {
    let mut v = vec![0u8; n];
    rng.fill(&mut v);
    for (d, s) in v.iter_mut().zip(head) {
        *d = *s;
    }
    v
}

#[test]
fn crc32_files_refuse_random_bodies() {
    let mut rng = Rng::new(0x5EED);
    let tries = 3000;
    let (mut map, mut wx, mut tz) = (0, 0, 0);
    // how many got as far as the CRC: the shaping must work for the test
    // to mean anything
    let (mut map_at_crc, mut tz_at_crc) = (0, 0);
    for _ in 0..tries {
        // map file: magic, version, zero reserved bytes, a sane box and a
        // payload length that matches, so only the CRC stands in the way
        let n = rng.range(mapfile::HEADER_LEN + mapfile::TRAILER_LEN, 600);
        let mut f = junk(&mut rng, n, b"");
        f[..4].copy_from_slice(&mapfile::MAGIC);
        f[4..8].copy_from_slice(&[mapfile::VERSION, 0, 0, 0]);
        let payload = (n - mapfile::HEADER_LEN - mapfile::TRAILER_LEN) as u32;
        for (i, v) in [
            41_000_000i32,
            -72_000_000,
            42_000_000,
            -71_000_000,
            10,
            1,
            payload as i32,
        ]
        .iter()
        .enumerate()
        {
            f[8 + 4 * i..12 + 4 * i].copy_from_slice(&v.to_le_bytes());
        }
        match mapfile::open(&mut mapfile::SliceSource(&f)) {
            Ok(_) => map += 1,
            Err(mapfile::Error::Crc) => map_at_crc += 1,
            Err(_) => {}
        }
        let mut w = junk(&mut rng, weather::cache::SIZE, b"SBWX\x01\x00");
        w[6..8].copy_from_slice(&(weather::cache::SIZE as u16).to_le_bytes());
        if weather::cache::load(&w).is_some() {
            wx += 1;
        }
        let tn = rng.range(20, 2000);
        let mut t = junk(&mut rng, tn, b"SBXTZ1");
        // a header that passes the shape checks: 180 rows of 100 centidegrees, 360 columns
        t[6..15].copy_from_slice(&[180, 0, 104, 1, 100, 0, 100, 0, 4]);
        let mut src: &[u8] = &t;
        match tz::file::Table::open(&mut src) {
            Ok(_) => tz += 1,
            Err(tz::file::Error::Crc) => tz_at_crc += 1,
            Err(_) => {}
        }
    }
    assert!(
        map_at_crc > tries * 9 / 10 && tz_at_crc > tries / 2,
        "shaping: {map_at_crc} map, {tz_at_crc} tz of {tries} reached the CRC"
    );
    assert_eq!(
        (map, wx, tz),
        (0, 0, 0),
        "random files passed a CRC-32 ({tries} tries each)"
    );
}

#[test]
fn crc16_and_signatures_refuse_random() {
    let mut rng = Rng::new(0xC16);
    let tries = 20_000;
    let mut fd = 0;
    for _ in 0..tries {
        let n = rng.range(7, 255);
        let b = junk(&mut rng, n, b"");
        if fdnet::wire::parse(&b).is_some() {
            fd += 1;
        }
    }
    // a 16-bit CRC: about 1 in 65536; 20,000 tries should give 0 or 1
    assert!(
        fd <= 3,
        "{fd} of {tries} random Field Day packets passed the CRC"
    );

    let key = [9u8; 32];
    let mut sync = 0;
    for _ in 0..tries {
        let n = rng.range(1, 300);
        let b = junk(&mut rng, n, b"");
        if awards::sync::proto::decode(&b, Some(&key)).is_ok() {
            sync += 1;
        }
    }
    assert_eq!(sync, 0, "random log-sync frames passed the keyed check");

    let pk = update::ed25519::public_key(&[3u8; 32]).unwrap();
    let mut mf = 0;
    for _ in 0..200 {
        let bn = rng.range(10, 400);
        let mut body = junk(&mut rng, bn, b"");
        body.extend_from_slice(b"\nend\nsig ");
        for _ in 0..64 {
            body.extend_from_slice(format!("{:02x}", rng.u8()).as_bytes());
        }
        body.push(b'\n');
        if update::manifest::read(&body, &[pk]).is_ok() {
            mf += 1;
        }
    }
    assert_eq!(mf, 0, "a random manifest passed the signature check");
}

#[test]
fn bch_and_bcs_refuse_random() {
    // POCSAG: a random 32-bit word is a codeword (or one bit from one,
    // which the decoder corrects) about 33 times in 2^11; an all-random
    // bit stream must give almost no messages
    let mut rng = Rng::new(0xB0C5);
    let mut msgs = 0;
    let bits = 200_000;
    let mut d = pocsag::proto::Decoder::new();
    for _ in 0..bits {
        d.push(rng.u8() & 1);
        while d.read().is_some() {
            msgs += 1;
        }
    }
    assert!(msgs <= 2, "{msgs} POCSAG messages from {bits} random bits");

    // ACARS: random bits through the framer; blocks may start, but with a
    // 16-bit BCS almost none should pass it
    let mut hunt = acars::block::Hunt::new();
    let mut framer = acars::block::Framer::new();
    let mut good = 0;
    for _ in 0..400_000 {
        let bit = rng.u8() & 1 == 1;
        if framer.inside() {
            if let Some(b) = framer.push_bit(bit) {
                if b.bcs_ok {
                    good += 1;
                }
            }
        } else if let Some(s) = hunt.push_bit(bit) {
            framer.start(s);
        }
    }
    assert!(good <= 1, "{good} random ACARS blocks passed the BCS");
}
