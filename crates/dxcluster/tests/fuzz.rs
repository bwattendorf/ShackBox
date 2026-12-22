//! Randomised line parser fuzzing: the parser must never panic and must
//! always return (an endless loop would hang this test). Seeded so a plain
//! `cargo test` runs the same cases every time; raise `FUZZ_ITERS` in the
//! environment for a longer soak.

use dxcluster::line::{parse_line, Line};
use dxcluster::store::SpotStore;
use std::hint::black_box;

struct Rng(u64);
impl Rng {
    fn new(seed: u64) -> Rng {
        Rng(seed | 1)
    }
    fn next(&mut self) -> u64 {
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.0 = x;
        x
    }
    fn range(&mut self, n: usize) -> usize {
        if n == 0 {
            0
        } else {
            (self.next() % n as u64) as usize
        }
    }
}

/// Bytes that appear in real cluster lines, so the fuzzer hits the parse
/// paths and not only the "ignore" fast exit.
const ALPHABET: &[u8] =
    b"DX de WWV WCY To ALL LOCAL K1ABC W1XYZ DL1 JA VK9 14074.0 7030 SFI=A=K=R=< >: /P /MM -12 Z0123456789\r\n\t.";

fn seeds() -> Vec<&'static [u8]> {
    vec![
        b"DX de K1ABC:     14074.0  W1XYZ        FT8 -12 dB          2359Z",
        b"WWV de AE5E <18>:   SFI=90, A=4, K=1, No Storms",
        b"WCY de DK0WCY-1 <10> : K=2 expK=0 A=7 R=12 SFI=74 SA=qui",
        b"To ALL de W1BAW: Net on 3.925 at 0100Z",
        b"login: ",
        b"DX de VK9/W1XYZ/P: 144174.000 ZL1AB/MM cq 0000Z FN42",
    ]
}

fn run(iters: u64) {
    let mut rng = Rng::new(0x5B0C_FEED ^ 0x9E37_79B9_7F4A_7C15);
    let seeds = seeds();
    let mut buf: Vec<u8> = Vec::with_capacity(300);
    let mut store: SpotStore<32> = SpotStore::new(600, 3600);
    for i in 0..iters {
        buf.clear();
        match rng.range(3) {
            // Pure random bytes.
            0 => {
                let len = rng.range(256);
                for _ in 0..len {
                    buf.push((rng.next() & 0xFF) as u8);
                }
            }
            // Random bytes from the cluster alphabet.
            1 => {
                let len = rng.range(200);
                for _ in 0..len {
                    buf.push(ALPHABET[rng.range(ALPHABET.len())]);
                }
            }
            // A seed with a handful of random mutations.
            _ => {
                buf.extend_from_slice(seeds[rng.range(seeds.len())]);
                let muts = rng.range(8);
                for _ in 0..muts {
                    if buf.is_empty() {
                        break;
                    }
                    let pos = rng.range(buf.len());
                    match rng.range(3) {
                        0 => buf[pos] = (rng.next() & 0xFF) as u8,
                        1 => {
                            buf.remove(pos);
                        }
                        _ => buf.insert(pos, ALPHABET[rng.range(ALPHABET.len())]),
                    }
                }
            }
        }
        let line = parse_line(&buf);
        black_box(&line);
        if let Line::Spot(s) = line {
            // The store must also survive arbitrary spots.
            store.add(s, i as i64);
        }
    }
    black_box(&store);
}

#[test]
fn parser_never_panics() {
    let iters: u64 = std::env::var("FUZZ_ITERS")
        .ok()
        .and_then(|s| s.parse().ok())
        .unwrap_or(200_000);
    run(iters);
}
