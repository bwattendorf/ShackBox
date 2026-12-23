//! A level's tables, generated from the table seed state.
//!
//! For each row of a bandwidth's table, in order, the generator draws: the
//! channel interleaver (a permutation of the coded bits, drawn by
//! rejection), the turbo interleaver (a permutation of the information
//! bits), then for a tone-shift row the hop of every symbol and the value
//! of each of the 24 pilots, or for a PSK/OFDM row the marker positions of
//! every carrier. So a level's tables depend on every row before it.

use crate::format::{coded_bits, info_bits, puncture_period, Kind, Row, PILOTS};
use crate::rng::Rnd;

/// Largest coded-bit count of a 500 Hz tone-shift row.
pub const MAX_N: usize = 612;
/// Largest information-bit count of a 500 Hz tone-shift row.
pub const MAX_K: usize = 300;
/// Largest symbol count (less the first) of a 500 Hz tone-shift row.
pub const MAX_SYM: usize = 228;
/// Most bits a permutation drawn here can have (largest row of any table).
const MAX_PERM: usize = 40_960;

/// Which values a permutation being drawn has had.
pub struct Seen {
    words: [u32; MAX_PERM / 32],
}

impl Seen {
    pub const fn new() -> Self {
        Seen {
            words: [0; MAX_PERM / 32],
        }
    }

    fn clear(&mut self, n: usize) {
        let w = n.div_ceil(32).min(self.words.len());
        self.words[..w].fill(0);
    }

    /// Mark `v`; true if it was new.
    #[inline]
    fn mark(&mut self, v: usize) -> bool {
        let (w, b) = (v / 32, 1u32 << (v % 32));
        match self.words.get_mut(w) {
            Some(word) if *word & b == 0 => {
                *word |= b;
                true
            }
            _ => false,
        }
    }
}

impl Default for Seen {
    fn default() -> Self {
        Self::new()
    }
}

/// Draw a permutation of `0..n` by rejection; the values in order go to
/// `out` (if given, it must hold `n`). False if `n` is too large.
pub fn permutation(rnd: &mut Rnd, n: usize, seen: &mut Seen, mut out: Option<&mut [u16]>) -> bool {
    if n > MAX_PERM || out.as_ref().is_some_and(|o| o.len() < n) {
        return false;
    }
    seen.clear(n);
    let mut count = 0;
    while count < n {
        let v = rnd.draw(n as u32) as usize;
        if v < n && seen.mark(v) {
            if let Some(o) = out.as_deref_mut() {
                o[count] = v as u16;
            }
            count += 1;
        }
    }
    true
}

/// Where the 24 pilots sit among a tone-shift frame's symbols (counted from
/// the second symbol). Does not depend on the seed.
pub fn pilot_positions(symbols: u16) -> [u16; PILOTS] {
    let inc = ((symbols as f64 - 2.0) / PILOTS as f64) as f32;
    let mut acc = 1.0f32;
    let mut out = [0u16; PILOTS];
    for o in out.iter_mut() {
        acc += inc;
        *o = (acc as u16).saturating_sub(2);
    }
    out
}

/// Number of hop choices of a tone-shift row.
fn choices(first: u8, last: u8, step: u8) -> u32 {
    let bins = (last - first) as u32 + 1;
    if step > 1 {
        bins / step as u32 + 1
    } else {
        bins
    }
}

/// Advance the generator past everything drawn for one row. False if the
/// row is malformed or too large.
pub fn skip_row(rnd: &mut Rnd, row: &Row, seen: &mut Seen) -> bool {
    if !permutation(rnd, coded_bits(row) as usize, seen, None)
        || !permutation(rnd, info_bits(row) as usize, seen, None)
    {
        return false;
    }
    match row.kind {
        Kind::Fsk {
            first, last, step, ..
        } => {
            let c = choices(first, last, step);
            for _ in 0..row.symbols.saturating_sub(1) {
                rnd.draw(c);
            }
            for _ in 0..PILOTS {
                rnd.draw(8);
            }
        }
        Kind::Psk { carriers, markers } => skip_markers(rnd, row.symbols, carriers, markers, None),
        Kind::Ofdm {
            carriers,
            markers,
            qam,
            first,
            ..
        } => skip_markers(
            rnd,
            row.symbols,
            carriers,
            markers,
            if qam { Some(first) } else { None },
        ),
    }
    true
}

/// Marker positions of a PSK or OFDM row, drawn only to keep the generator
/// in step. `qam_first` is the first bin of a QAM OFDM row.
fn skip_markers(rnd: &mut Rnd, symbols: u16, carriers: u8, markers: u8, qam_first: Option<u8>) {
    let mut seen = [0u32; 32];
    let want = (markers as usize).min(seen.len());
    for c in 0..carriers as u32 {
        let mut n = 0;
        while n < want {
            let v = match qam_first {
                Some(f) => {
                    3 + (f as u32 + c) % 2 + 8 * rnd.draw((symbols as u32).saturating_sub(3) / 8)
                }
                None => 5 + rnd.draw((symbols as u32).saturating_sub(8)),
            };
            if !seen[..n].contains(&v) {
                seen[n] = v;
                n += 1;
            }
        }
    }
}

/// Everything a receiver needs for one 500 Hz tone-shift level.
#[derive(Clone)]
pub struct FskLevel {
    /// Row number, 1-based.
    pub number: u8,
    pub symbols: u16,
    pub sps: u16,
    pub first: u8,
    pub last: u8,
    pub step: u8,
    pub bps: u8,
    pub n: u16,
    pub k: u16,
    pub period: u16,
    /// On-air bit `i` is coded bit `channel[i]`.
    pub channel: [u16; MAX_N],
    /// The second constituent encoder's input `j` is information bit `turbo[j]`.
    pub turbo: [u16; MAX_K],
    /// Hop (tone bin before the value is added) of each symbol after the first.
    pub hops: [u8; MAX_SYM],
    pub pilot_at: [u16; PILOTS],
    pub pilot_value: [u8; PILOTS],
}

impl FskLevel {
    pub const fn new() -> Self {
        FskLevel {
            number: 0,
            symbols: 0,
            sps: 0,
            first: 0,
            last: 0,
            step: 0,
            bps: 0,
            n: 0,
            k: 0,
            period: 0,
            channel: [0; MAX_N],
            turbo: [0; MAX_K],
            hops: [0; MAX_SYM],
            pilot_at: [0; PILOTS],
            pilot_value: [0; PILOTS],
        }
    }

    /// Symbols after the first (the ones that are received).
    pub fn used_symbols(&self) -> usize {
        (self.symbols as usize).saturating_sub(1)
    }

    /// Tone bins of the frame.
    pub fn nbins(&self) -> usize {
        (self.last - self.first) as usize + 1
    }

    /// Tone bin of symbol `s` for value `t`.
    pub fn tone(&self, s: usize, t: usize) -> usize {
        let nb = self.nbins();
        let h = (self.hops[s] as usize).saturating_sub(self.first as usize);
        self.first as usize + (h + self.step as usize * t) % nb
    }

    /// Bytes of a frame (information bits / 8).
    pub fn frame_bytes(&self) -> usize {
        self.k as usize / 8
    }

    /// Whether symbol `s` is a pilot.
    pub fn is_pilot(&self, s: usize) -> bool {
        self.pilot_at.iter().any(|&p| p as usize == s)
    }
}

impl Default for FskLevel {
    fn default() -> Self {
        Self::new()
    }
}

/// Generate level `number` (1-based) of `rows` from the table seed state.
/// False if that row is not a tone-shift row this receiver can hold.
pub fn generate(
    rows: &[Row],
    number: usize,
    state: u32,
    seen: &mut Seen,
    out: &mut FskLevel,
) -> bool {
    let mut rnd = Rnd::at(state);
    let Some(target) = number.checked_sub(1).and_then(|i| rows.get(i)) else {
        return false;
    };
    for row in &rows[..number - 1] {
        if !skip_row(&mut rnd, row, seen) {
            return false;
        }
    }
    generate_row(&mut rnd, target, number as u8, seen, out)
}

/// Generate one tone-shift row from the generator as it stands at the row's
/// start.
pub fn generate_row(
    rnd: &mut Rnd,
    row: &Row,
    number: u8,
    seen: &mut Seen,
    out: &mut FskLevel,
) -> bool {
    let Kind::Fsk {
        sps,
        first,
        last,
        step,
    } = row.kind
    else {
        return false;
    };
    let (n, k) = (coded_bits(row) as usize, info_bits(row) as usize);
    let used = row.symbols as usize - 1;
    let Some(period) = puncture_period(row.rate) else {
        return false;
    };
    if n > MAX_N || k > MAX_K || used > MAX_SYM || row.bps == 0 || row.bps > 4 || first > last {
        return false;
    }
    out.number = number;
    out.symbols = row.symbols;
    out.sps = sps;
    out.first = first;
    out.last = last;
    out.step = step;
    out.bps = row.bps;
    out.n = n as u16;
    out.k = k as u16;
    out.period = period;
    if !permutation(rnd, n, seen, Some(&mut out.channel))
        || !permutation(rnd, k, seen, Some(&mut out.turbo))
    {
        return false;
    }
    let c = choices(first, last, step);
    for (i, h) in out.hops[..used].iter_mut().enumerate() {
        let odd_start = (step > 1 && i % 2 == 0) as u32;
        *h = (first as u32 + odd_start + step as u32 * rnd.draw(c)) as u8;
    }
    out.pilot_at = pilot_positions(row.symbols);
    let unit = (1u32 << row.bps) / 8;
    for v in out.pilot_value.iter_mut() {
        *v = (unit * rnd.draw(8)) as u8;
    }
    true
}

/// The whitening sequence: one bit per draw of two.
pub fn whitening(state: u32, out: &mut [u8]) {
    let mut rnd = Rnd::at(state);
    for b in out.iter_mut() {
        *b = rnd.draw(2) as u8;
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::format::{ROWS_2300, ROWS_2750, ROWS_500};

    #[test]
    fn row_sizes_fit_the_code() {
        // Every row's coded bits hold the punctured turbo code and its tail.
        for rows in [&ROWS_500, &ROWS_2300, &ROWS_2750] {
            for row in rows.iter() {
                let (n, k) = (coded_bits(row), info_bits(row));
                let p = puncture_period(row.rate).unwrap_or(0) as u32;
                assert!(p > 0, "{row:?}");
                // Parity bits kept: the first code at t % p == 0, the second at t % p == p / 2.
                let parity = (0..k).filter(|t| p == 1 || t % p == 0).count() as u32
                    + (0..k).filter(|t| p == 1 || t % p == p / 2).count() as u32;
                assert!(k + parity + 12 <= n, "{row:?}: {k} {n}");
                assert!(k > 0);
            }
        }
        assert_eq!(
            (coded_bits(&ROWS_500[0]), info_bits(&ROWS_500[0])),
            (300, 96)
        );
    }

    #[test]
    fn pilots_are_spread_and_distinct() {
        for row in ROWS_500
            .iter()
            .filter(|r| matches!(r.kind, Kind::Fsk { .. }))
        {
            let p = pilot_positions(row.symbols);
            assert!(p.windows(2).all(|w| w[0] < w[1]), "{p:?}");
            assert!((p[PILOTS - 1] as usize) < row.symbols as usize - 1);
        }
    }

    #[test]
    fn generated_tables_are_permutations_and_in_band() {
        let mut seen = Seen::new();
        let mut lv = FskLevel::new();
        for number in [1usize, 2, 3, 15] {
            assert!(
                generate(&ROWS_500, number, 0x123486, &mut seen, &mut lv),
                "{number}"
            );
            let n = lv.n as usize;
            let mut c: std::vec::Vec<u16> = lv.channel[..n].to_vec();
            c.sort_unstable();
            assert!(c.iter().enumerate().all(|(i, &v)| v as usize == i));
            let k = lv.k as usize;
            let mut t: std::vec::Vec<u16> = lv.turbo[..k].to_vec();
            t.sort_unstable();
            assert!(t.iter().enumerate().all(|(i, &v)| v as usize == i));
            for s in 0..lv.used_symbols() {
                for v in 0..1usize << lv.bps {
                    let b = lv.tone(s, v);
                    assert!((lv.first as usize..=lv.last as usize).contains(&b));
                }
            }
        }
        // Different seeds give different tables; the same seed the same.
        let mut other = FskLevel::new();
        assert!(generate(&ROWS_500, 1, 0x123586, &mut seen, &mut other));
        assert_ne!(other.channel[..300], lv.channel[..300]);
        let mut again = FskLevel::new();
        assert!(generate(&ROWS_500, 15, 0x123486, &mut seen, &mut again));
        assert_eq!(
            again.channel[..again.n as usize],
            lv.channel[..lv.n as usize]
        );
    }

    #[test]
    fn non_tone_shift_rows_and_bad_numbers_are_refused() {
        let mut seen = Seen::new();
        let mut lv = FskLevel::new();
        assert!(!generate(&ROWS_500, 4, 0x86, &mut seen, &mut lv));
        assert!(!generate(&ROWS_500, 0, 0x86, &mut seen, &mut lv));
        assert!(!generate(&ROWS_500, 18, 0x86, &mut seen, &mut lv));
        // 2300 Hz level 4 is tone shift but larger than this receiver holds.
        assert!(!generate(&ROWS_2300, 4, 0x86, &mut seen, &mut lv));
    }

    #[test]
    fn whole_tables_can_be_skipped() {
        let mut seen = Seen::new();
        for rows in [&ROWS_500, &ROWS_2300, &ROWS_2750] {
            let mut rnd = Rnd::at(0x424286);
            for row in rows.iter() {
                assert!(skip_row(&mut rnd, row, &mut seen));
            }
        }
    }

    fn fnv(vals: impl Iterator<Item = u32>) -> u64 {
        let mut h = 0xcbf2_9ce4_8422_2325u64;
        for v in vals {
            h ^= (v & 0xFFFF) as u64;
            h = h.wrapping_mul(0x100_0000_01b3);
        }
        h
    }

    #[test]
    fn tables_match_vara_by_ears_generator() {
        // Reference values printed by vara-by-ear's own `build_levels` and
        // `whitening` (commit 39a44cf, run 2026-12-16) for two arbitrary
        // states: FNV-1a over channel, turbo, hops, pilot_at, pilot_value.
        let want: [(u32, usize, u64); 8] = [
            (0x123486, 1, 0xf447_dafe_6d2c_3750),
            (0x123486, 2, 0x9ded_25b3_4e1f_a0d5),
            (0x123486, 3, 0x1a71_a9e5_fe2d_5c4e),
            (0x123486, 15, 0x949f_bc4a_4621_3b0f),
            (0xabcd86, 1, 0x9101_c789_9746_7d55),
            (0xabcd86, 2, 0x2d4a_0a7f_3461_36c5),
            (0xabcd86, 3, 0x9e2b_4c56_b64d_8e79),
            (0xabcd86, 15, 0xb320_9195_8845_9643),
        ];
        let mut seen = Seen::new();
        let mut lv = FskLevel::new();
        for (state, number, hash) in want {
            assert!(generate(&ROWS_500, number, state, &mut seen, &mut lv));
            let (n, k, s) = (lv.n as usize, lv.k as usize, lv.used_symbols());
            let all = lv.channel[..n]
                .iter()
                .map(|&v| v as u32)
                .chain(lv.turbo[..k].iter().map(|&v| v as u32))
                .chain(lv.hops[..s].iter().map(|&v| v as u32))
                .chain(lv.pilot_at.iter().map(|&v| v as u32))
                .chain(lv.pilot_value.iter().map(|&v| v as u32));
            assert_eq!(fnv(all), hash, "state {state:x} level {number}");
        }
        assert!(generate(&ROWS_500, 1, 0x123486, &mut seen, &mut lv));
        assert_eq!(lv.channel[..5], [279, 25, 31, 163, 274]);
        assert_eq!(lv.hops[..5], [71, 70, 75, 68, 65]);
        let mut w = [0u8; 64];
        whitening(0x123486, &mut w);
        let text: std::string::String = w.iter().map(|&b| (b'0' + b) as char).collect();
        assert_eq!(
            text,
            "1001101101010000100011111010110000010001110111101100001101111001"
        );
        assert_eq!(Rnd::seeded(1).state, 0x3f_f086);
        assert_eq!(Rnd::seeded(12345).state, 0x5c_4886);
    }

    #[test]
    fn whitening_is_the_generators_top_bit() {
        let mut w = [0u8; 64];
        whitening(0x555586, &mut w);
        let mut r = Rnd::at(0x555586);
        for &b in &w {
            r.step();
            assert_eq!(b as u32, r.state >> 23);
        }
        assert!(w.contains(&1) && w.contains(&0));
    }
}
