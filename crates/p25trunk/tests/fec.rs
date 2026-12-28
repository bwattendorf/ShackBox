//! The NID and TSBK codes at and past their limits, with the test
//! encoder's own tables (and the BCH generator as the published octal).
mod common;
use common::*;
use p25trunk::{bch, crc, trellis};

fn levels(d: &[u8]) -> [f32; 98] {
    let mut v = [0.0f32; 98];
    for (o, &x) in v.iter_mut().zip(d) {
        *o = trellis::level(x);
    }
    v
}

fn random_block(rng: &mut Rng) -> [u8; 12] {
    let mut h = [0u8; 10];
    for b in h.iter_mut() {
        *b = rng.next() as u8;
    }
    tsbk_bytes(h)
}

#[test]
fn tsbk_clean_and_every_single_dibit_error() {
    let mut rng = Rng(11);
    for _ in 0..20 {
        let b = random_block(&mut rng);
        let d = tsbk_dibits(&b);
        let (out, n) = trellis::decode(&levels(&d));
        assert_eq!(out, b);
        assert_eq!(n, 0);
        assert!(crc::tsbk_ok(&out));
        for pos in 0..98 {
            for flip in 1..4u8 {
                let mut e = d.clone();
                e[pos] ^= flip;
                let (out, n) = trellis::decode(&levels(&e));
                assert_eq!(out, b, "pos {pos} flip {flip}");
                assert_eq!(n, 1);
            }
        }
    }
}

#[test]
fn tsbk_many_errors_never_a_wrong_block() {
    // k random dibit errors: how often the block comes back, and never a
    // different block with a good CRC. The CRC has 16 bits, so about one
    // wrong block in 65536 would pass it by chance: the same errors every
    // run (a BTreeSet: a HashSet's order, and with it the errors, changes)
    let mut rng = Rng(12);
    let mut table = Vec::new();
    for k in 1..=12usize {
        let mut good = 0;
        let mut wrong = 0;
        let trials = 1000;
        for _ in 0..trials {
            let b = random_block(&mut rng);
            let mut d = tsbk_dibits(&b);
            let mut hit = std::collections::BTreeSet::new();
            while hit.len() < k {
                hit.insert(rng.below(98) as usize);
            }
            for &p in &hit {
                d[p] ^= 1 + rng.below(3) as u8;
            }
            let (out, _) = trellis::decode(&levels(&d));
            if crc::tsbk_ok(&out) {
                if out == b {
                    good += 1;
                } else {
                    wrong += 1;
                }
            }
        }
        table.push((k, good, wrong, trials));
        assert_eq!(wrong, 0, "{k} errors: a wrong block passed the CRC");
    }
    println!("dibit errors / blocks recovered of 1000");
    for (k, g, _, t) in &table {
        println!("{k:3} {g:5}/{t}");
    }
    assert_eq!(table[0].1, 1000);
    assert!(table[1].1 >= 900);
}

#[test]
fn nid_bch_published_generator_round_trip_and_limits() {
    let mut rng = Rng(13);
    assert_eq!(bch::generator(), 0o6331141367235453);
    let mut refused = [0u32; 20];
    let mut wrong = [0u32; 20];
    for t in 0..4000u32 {
        let nac = (rng.next() & 0xFFF) as u16;
        let duid = (rng.next() & 0xF) as u8;
        let w = nid(nac, duid) >> 1; // drop the parity bit
        let ne = (t % 20) as usize;
        let mut e = 0u64;
        while (e.count_ones() as usize) < ne {
            e |= 1 << rng.below(63);
        }
        match bch::decode(w ^ e) {
            Some((info, _)) if info == (nac << 4 | duid as u16) => {
                // past 11 errors the right word can only come back by chance
                assert!(ne <= 11, "{ne} errors decoded right");
            }
            Some(_) => wrong[ne] += 1,
            None => refused[ne] += 1,
        }
        if ne <= 11 {
            assert_eq!(
                bch::decode(w ^ e),
                Some((nac << 4 | duid as u16, ne as u32))
            );
        }
    }
    println!("bit errors / refused / decoded to another NID (of 200)");
    for k in 12..20 {
        println!("{k:3} {:4} {:4}", refused[k], wrong[k]);
    }
}
