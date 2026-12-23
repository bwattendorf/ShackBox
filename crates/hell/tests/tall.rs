//! Full-resolution (14 slots a column, 245 slots a second) Feld Hell: made by
//! a separate synthesiser here (hard-keyed tone, raised-cosine edges over two
//! samples at 8 kHz), not by our transmitter.
use hell::tall::{TallDecoder, SLOT_RATE, TALL_ROWS};

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        self.0 >> 33
    }
}

/// `cols` columns of 14 slots (bit 0 the bottom slot, sent first), keyed on a
/// tone at 8 kHz; a column whose slots are all random would be far from text,
/// so each column is two random runs, like glyph strokes.
fn picture(seed: u64, cols: usize) -> Vec<u16> {
    let mut r = Rng(seed);
    (0..cols)
        .map(|_| {
            let a = r.next() as usize % 14;
            let len = 1 + r.next() as usize % 6;
            let b = r.next() as usize % 14;
            let mut v = 0u16;
            for k in a..(a + len).min(14) {
                v |= 1 << k;
            }
            v | (1 << b)
        })
        .collect()
}

fn audio(p: &[u16], tone: f64, lead_slots: usize, rate_scale: f64) -> Vec<i16> {
    let fs = 8000.0;
    let slot = fs / (SLOT_RATE as f64 * rate_scale);
    let slots: Vec<bool> = p
        .iter()
        .flat_map(|&c| (0..14).map(move |k| c >> k & 1 == 1))
        .collect();
    let n = ((slots.len() + 2 * lead_slots) as f64 * slot) as usize;
    let mut env = 0.0f64;
    (0..n)
        .map(|i| {
            let k = (i as f64 / slot) as usize;
            let on = k >= lead_slots && slots.get(k - lead_slots).copied().unwrap_or(false);
            env += ((on as u8 as f64) - env) * 0.35;
            (8000.0 * env * (2.0 * std::f64::consts::PI * tone * i as f64 / fs).sin()) as i16
        })
        .collect()
}

fn read(a: &[i16], slips: usize) -> Vec<[u8; TALL_ROWS]> {
    let mut d = TallDecoder::new(8000, 1000.0);
    for _ in 0..slips {
        d.slip_one();
    }
    let mut cols = Vec::new();
    for c in a.chunks(400) {
        d.push(c, &mut |col| cols.push(*col));
    }
    cols
}

/// Fewest wrong slots over where the picture may start in what was read
/// (the first two columns are skipped: the receiver is opening).
fn wrong(cols: &[[u8; TALL_ROWS]], p: &[u16]) -> usize {
    let want: Vec<[u8; TALL_ROWS]> = p
        .iter()
        .skip(2)
        .map(|&c| {
            let mut col = [0u8; TALL_ROWS];
            for k in 0..14 {
                // Top slot first.
                col[13 - k] = if c >> k & 1 == 1 { 255 } else { 0 };
            }
            col
        })
        .collect();
    (0..cols.len().saturating_sub(want.len()) + 1)
        .map(|o| {
            (0..want.len())
                .map(|i| match cols.get(o + i) {
                    Some(c) => (0..14)
                        .filter(|&k| (c[k] > 127) != (want[i][k] > 127))
                        .count(),
                    None => 14,
                })
                .sum()
        })
        .min()
        .unwrap_or(usize::MAX)
}

#[test]
fn a_full_resolution_picture_reads_back_at_exactly_one_of_fourteen_slips() {
    let p = picture(5, 60);
    let a = audio(&p, 1000.0, 8000 / 245 * 10 + 3, 1.0);
    let mut padded = vec![0i16; 4000];
    padded.extend(&a);
    padded.extend(vec![0i16; 4000]);
    let total = 60 * 14;
    let results: Vec<usize> = (0..14).map(|s| wrong(&read(&padded, s), &p)).collect();
    let good: Vec<usize> = (0..14)
        .filter(|&s| results[s] * 100 <= total / 20)
        .collect();
    // Exactly one slip reads (5% of slots at most wrong), the rest are
    // clearly worse.
    assert_eq!(good.len(), 1, "{results:?}");
    let best = results[good[0]];
    assert!(
        results
            .iter()
            .enumerate()
            .all(|(s, &w)| s == good[0] || w > best * 2 + 20),
        "{results:?}"
    );
}

#[test]
fn a_sender_clock_half_a_percent_slow_still_reads() {
    let p = picture(9, 60);
    let a = audio(&p, 1000.0, 8000 / 245 * 10 + 3, 1.0 / 1.005);
    let mut padded = vec![0i16; 4000];
    padded.extend(&a);
    padded.extend(vec![0i16; 4000]);
    let best = (0..14).map(|s| wrong(&read(&padded, s), &p)).min().unwrap();
    assert!(
        best * 100 <= 60 * 14 * 5,
        "{best} wrong slots of {}",
        60 * 14
    );
}

#[test]
fn fourteen_slips_come_back_to_where_it_started() {
    let p = picture(5, 60);
    let a = audio(&p, 1000.0, 8000 / 245 * 10 + 3, 1.0);
    let mut padded = vec![0i16; 4000];
    padded.extend(&a);
    padded.extend(vec![0i16; 4000]);
    for s in 0..14 {
        assert_eq!(
            read(&padded, s),
            read(&padded, s + 14),
            "slip {s} and {}",
            s + 14
        );
    }
}
