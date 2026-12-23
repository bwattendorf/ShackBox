//! Tone-shift frames: finding one in a stretch of baseband audio by its
//! pilots, and reading its symbols into soft bits for the turbo decoder.
//!
//! The audio here is complex baseband at [`BB_RATE`] (750 Hz), mixed down so
//! that 1500 Hz is 0 Hz. A symbol of a row with `sps` samples at 3 kHz is
//! `sps / 4` samples here, and a `sps`-point FFT of one symbol (zero padded
//! four times) gives power every quarter of a tone bin: quarter bin `q`
//! (`q * 750 / sps` Hz of audio) is FFT index `q mod sps`. Rows of the
//! spectrogram are an eighth of a symbol apart, as in vara-by-ear.

use crate::crc;
use crate::format::{GRAY, PILOTS};
use crate::tables::{FskLevel, MAX_K, MAX_N, MAX_SYM};
use crate::turbo::{self, Turbo};

/// Baseband sample rate.
pub const BB_RATE: u32 = 750;
/// Rows (spectrogram time steps) per symbol.
pub const STEPS: usize = 8;
/// Frequency points per tone bin.
pub const OVERSAMPLE: i32 = 4;
/// Largest FFT.
pub const MAX_FFT: usize = 128;
/// Most tone bins of a 500 Hz level.
pub const MAX_BINS: usize = 21;
/// Most bytes in a 500 Hz frame.
pub const MAX_FRAME: usize = MAX_K / 8;
/// Half-width of the tuning search, Hz.
pub const TUNE_HZ: i32 = 60;
/// Pilots that must line up before a position is decoded (of 24).
pub const MIN_PILOTS: u8 = 14;
const MAX_DATA: usize = MAX_SYM - PILOTS;

/// One complex baseband sample.
pub type Cplx = [i16; 2];

/// Samples per symbol, FFT size and samples per row of a row with `sps`.
pub fn geometry(sps: u16) -> (usize, usize, usize) {
    let len = sps as usize / 4;
    (len, sps as usize, (len / STEPS).max(1))
}

/// Quarter bins of the tuning search for a row with `sps`.
pub fn tune_span(sps: u16) -> i32 {
    // round(60 / (3000 / sps) * 4)
    (TUNE_HZ * sps as i32 * OVERSAMPLE + 1500) / 3000
}

/// A frame position found by its pilots.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Candidate {
    /// First row (eighth of a symbol) of the frame in the stretch.
    pub start: usize,
    /// Tuning, quarter bins.
    pub offset: i32,
    /// Pilots that lined up (of 24).
    pub hits: u8,
    /// Tie-break: pilot energy share.
    pub energy: f32,
}

/// Bytes of a decoded frame.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct FrameBytes {
    pub bytes: [u8; MAX_FRAME],
    pub len: u8,
}

impl FrameBytes {
    pub fn as_slice(&self) -> &[u8] {
        &self.bytes[..self.len as usize]
    }
}

/// Twiddles for FFTs up to [`MAX_FFT`] points.
pub struct Fft {
    tw: [(f32, f32); MAX_FFT / 2],
}

impl Fft {
    pub fn new() -> Self {
        let mut f = Self::zeroed();
        f.init();
        f
    }

    /// All zeros (for static placement); call [] before use.
    pub const fn zeroed() -> Self {
        Fft {
            tw: [(0.0, 0.0); MAX_FFT / 2],
        }
    }

    /// Fill in the twiddles.
    pub fn init(&mut self) {
        for (k, t) in self.tw.iter_mut().enumerate() {
            let a = -2.0 * core::f32::consts::PI * k as f32 / MAX_FFT as f32;
            *t = (libm::cosf(a), libm::sinf(a));
        }
    }

    /// Power of the `len` samples of `seg` from `at`, zero padded to `n`
    /// points (a power of two up to [`MAX_FFT`]), into `out[..n]`. False if
    /// the samples are not all there.
    pub fn power(
        &self,
        seg: &[Cplx],
        at: usize,
        len: usize,
        n: usize,
        out: &mut [f32; MAX_FFT],
    ) -> bool {
        let Some(x) = seg.get(at..at + len) else {
            return false;
        };
        if !n.is_power_of_two() || n > MAX_FFT || len > n || n < 2 {
            return false;
        }
        let mut re = [0.0f32; MAX_FFT];
        let mut im = [0.0f32; MAX_FFT];
        for (i, s) in x.iter().enumerate() {
            re[i] = s[0] as f32;
            im[i] = s[1] as f32;
        }
        let bits = n.trailing_zeros();
        for i in 0..n {
            let j = ((i as u32).reverse_bits() >> (32 - bits)) as usize;
            if j > i {
                re.swap(i, j);
                im.swap(i, j);
            }
        }
        let mut size = 2;
        while size <= n {
            let stride = MAX_FFT / size;
            for base in (0..n).step_by(size) {
                for k in 0..size / 2 {
                    let (wr, wi) = self.tw[k * stride];
                    let (a, b) = (base + k, base + k + size / 2);
                    let tr = re[b] * wr - im[b] * wi;
                    let ti = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - tr;
                    im[b] = im[a] - ti;
                    re[a] += tr;
                    im[a] += ti;
                }
            }
            size *= 2;
        }
        for i in 0..n {
            out[i] = re[i] * re[i] + im[i] * im[i];
        }
        true
    }
}

impl Default for Fft {
    fn default() -> Self {
        Self::new()
    }
}

/// Power at absolute quarter bin `q` of a row made with an `n`-point FFT.
#[inline]
pub fn at_q(power: &[f32; MAX_FFT], n: usize, q: i32) -> f32 {
    power[q.rem_euclid(n as i32) as usize]
}

/// The median of `v` (reordered).
pub fn median(v: &mut [f32]) -> f32 {
    if v.is_empty() {
        return 0.0;
    }
    let m = v.len() / 2;
    let (_, x, _) = v.select_nth_unstable_by(m, |a, b| a.total_cmp(b));
    *x
}

/// Working memory for reading frames (about 45 kB).
pub struct Workspace {
    fft: Fft,
    row: [f32; MAX_FFT],
    pilot_rows: [[f32; MAX_FFT]; PILOTS],
    /// Power of each tone bin of each symbol.
    bins: [[f32; MAX_BINS]; MAX_SYM],
    /// Normalised tone amplitude of each value of each data symbol.
    tones: [[f32; 8]; MAX_DATA],
    scratch: [f32; MAX_DATA * 8],
    soft: [f32; MAX_N],
    coded: [f32; MAX_N],
    onair: [u8; MAX_N],
    turbo: Turbo,
    /// Decoded information bits (one per byte) of the last [`Self::decode_bits`].
    pub bits: [u8; MAX_K],
}

impl Workspace {
    pub fn new() -> Self {
        let mut w = Self::zeroed();
        w.init();
        w
    }

    /// All zeros (for static placement); call [] before use.
    pub const fn zeroed() -> Self {
        Workspace {
            fft: Fft::zeroed(),
            row: [0.0; MAX_FFT],
            pilot_rows: [[0.0; MAX_FFT]; PILOTS],
            bins: [[0.0; MAX_BINS]; MAX_SYM],
            tones: [[0.0; 8]; MAX_DATA],
            scratch: [0.0; MAX_DATA * 8],
            soft: [0.0; MAX_N],
            coded: [0.0; MAX_N],
            onair: [0; MAX_N],
            turbo: Turbo::new(),
            bits: [0; MAX_K],
        }
    }

    /// Prepare the FFT.
    pub fn init(&mut self) {
        self.fft.init();
    }

    /// The FFT, for other analysis of the same audio.
    pub fn fft(&self) -> &Fft {
        &self.fft
    }

    /// Rows (eighths of a symbol) of `lv` that fit in `seg` as frame starts.
    pub fn starts(seg_len: usize, lv: &FskLevel) -> usize {
        let (len, _, hop) = geometry(lv.sps);
        let span = (lv.used_symbols() - 1) * STEPS * hop + len;
        if seg_len < span {
            0
        } else {
            (seg_len - span) / hop + 1
        }
    }

    /// Search starts `lo..hi` (rows) and the tuning range for the frame
    /// positions whose pilots line up best. The best few, best first, go to
    /// `out`; returns how many (all with at least [`MIN_PILOTS`]).
    pub fn search(
        &mut self,
        seg: &[Cplx],
        lv: &FskLevel,
        lo: usize,
        hi: usize,
        out: &mut [Candidate],
    ) -> usize {
        let (len, n, hop) = geometry(lv.sps);
        let span = tune_span(lv.sps);
        let values = 1usize << lv.bps;
        let hi = hi.min(Self::starts(seg.len(), lv));
        let mut found = 0;
        for start in lo..hi {
            let mut ok = true;
            for (p, r) in self.pilot_rows.iter_mut().enumerate() {
                let at = (start + STEPS * lv.pilot_at[p] as usize) * hop;
                ok &= self.fft.power(seg, at, len, n, r);
            }
            if !ok {
                break;
            }
            let mut best = Candidate::default();
            for offset in -span..=span {
                let mut hits = 0u8;
                let mut energy = 0.0f32;
                for (p, r) in self.pilot_rows.iter().enumerate() {
                    let s = lv.pilot_at[p] as usize;
                    let want = lv.pilot_value[p] as usize;
                    let (mut arg, mut top, mut sum) = (0usize, -1.0f32, 0.0f32);
                    for t in 0..values {
                        let e = at_q(r, n, OVERSAMPLE * lv.tone(s, t) as i32 + offset);
                        sum += e;
                        if e > top {
                            top = e;
                            arg = t;
                        }
                    }
                    hits += (arg == want) as u8;
                    energy +=
                        at_q(r, n, OVERSAMPLE * lv.tone(s, want) as i32 + offset) / (sum + 1e-20);
                }
                if hits > best.hits || (hits == best.hits && energy > best.energy) {
                    best = Candidate {
                        start,
                        offset,
                        hits,
                        energy,
                    };
                }
            }
            if best.hits < MIN_PILOTS {
                continue;
            }
            insert(out, &mut found, best);
        }
        found
    }

    /// Read the frame at `start` (row) and tuning `offset` (quarter bins)
    /// into normalised tone amplitudes. False if it does not fit in `seg`.
    pub fn read_tones(&mut self, seg: &[Cplx], lv: &FskLevel, start: usize, offset: i32) -> bool {
        let (len, n, hop) = geometry(lv.sps);
        let used = lv.used_symbols();
        let nb = lv.nbins();
        if used > MAX_SYM || nb > MAX_BINS || lv.bps > 3 {
            return false;
        }
        for s in 0..used {
            let at = (start + STEPS * s) * hop;
            if !self.fft.power(seg, at, len, n, &mut self.row) {
                return false;
            }
            for b in 0..nb {
                self.bins[s][b] = at_q(
                    &self.row,
                    n,
                    OVERSAMPLE * (lv.first as i32 + b as i32) + offset,
                );
            }
        }
        // What is always there in a bin (a carrier, a birdie) is its median
        // over the frame: the frame's own tones hop.
        let mut floor = [0.0f32; MAX_BINS];
        for (b, f) in floor[..nb].iter_mut().enumerate() {
            for s in 0..used {
                self.scratch[s] = self.bins[s][b];
            }
            *f = median(&mut self.scratch[..used]);
        }
        let values = 1usize << lv.bps;
        let mut d = 0;
        for s in 0..used {
            if lv.is_pilot(s) {
                continue;
            }
            for t in 0..values {
                let b = lv.tone(s, t) - lv.first as usize;
                let e = (self.bins[s][b] - floor[b]).max(0.0);
                self.tones[d][t] = libm::sqrtf(e);
            }
            d += 1;
        }
        let count = d * values;
        if count == 0 || count > self.scratch.len() {
            return false;
        }
        for (i, x) in self.scratch[..count].iter_mut().enumerate() {
            *x = self.tones[i / values][i % values];
        }
        let m = median(&mut self.scratch[..count]) + 1e-20;
        for row in self.tones[..d].iter_mut() {
            for x in row[..values].iter_mut() {
                *x /= m;
            }
        }
        true
    }

    /// Turn the tones read by [`Self::read_tones`] into soft bits (first bit
    /// of a symbol its most significant if `msb_first`) and decode them into
    /// [`Self::bits`].
    pub fn decode_bits(&mut self, lv: &FskLevel, msb_first: bool) -> bool {
        let bps = lv.bps as usize;
        let values = 1usize << bps;
        let n = lv.n as usize;
        let data = lv.used_symbols().saturating_sub(PILOTS);
        if data * bps < n || n > MAX_N || bps > 3 || data > MAX_DATA {
            return false;
        }
        for d in 0..data {
            for b in 0..bps {
                let shift = if msb_first { bps - 1 - b } else { b };
                let (mut one, mut zero) = (f32::MIN, f32::MIN);
                for (v, &g) in GRAY.iter().enumerate().take(values) {
                    let e = self.tones[d][g as usize];
                    if (v >> shift) & 1 == 1 {
                        one = one.max(e);
                    } else {
                        zero = zero.max(e);
                    }
                }
                let i = d * bps + b;
                if i < n {
                    self.soft[i] = one - zero;
                }
            }
        }
        for i in 0..n {
            self.coded[lv.channel[i] as usize] = self.soft[i];
        }
        let k = lv.k as usize;
        self.turbo.decode(
            &self.coded[..n],
            &lv.turbo[..k],
            lv.period as usize,
            &mut self.bits[..k],
        )
    }

    /// Whether re-encoding [`Self::bits`] gives every on-air bit's sign as
    /// received (the frame came through exactly as sent).
    pub fn reencodes_exactly(&mut self, lv: &FskLevel) -> bool {
        let (n, k) = (lv.n as usize, lv.k as usize);
        let mut coded = [0u8; MAX_N];
        if turbo::encode(
            &self.bits[..k],
            &lv.turbo[..k],
            lv.period as usize,
            &mut coded[..n],
        )
        .is_none()
        {
            return false;
        }
        for i in 0..n {
            self.onair[i] = coded[lv.channel[i] as usize];
        }
        (0..n).all(|i| self.onair[i] == (self.soft[i] > 0.0) as u8)
    }

    /// The frame bytes: [`Self::bits`] with the whitening removed, packed
    /// most significant bit first.
    pub fn frame(&self, lv: &FskLevel, white: &[u8]) -> Option<FrameBytes> {
        let len = lv.frame_bytes();
        if len > MAX_FRAME || white.len() < len * 8 {
            return None;
        }
        let mut f = FrameBytes {
            bytes: [0; MAX_FRAME],
            len: len as u8,
        };
        for (i, byte) in f.bytes[..len].iter_mut().enumerate() {
            for b in 0..8 {
                *byte = (*byte << 1) | ((self.bits[i * 8 + b] ^ white[i * 8 + b]) & 1);
            }
        }
        Some(f)
    }

    /// Read and decode the frame at a position with known whitening: the
    /// frame if its checksum passes in either bit order. With
    /// `accept_exact`, a frame whose checksum fails but which re-encodes to
    /// exactly what was received is returned too, with `false`.
    pub fn decode_at(
        &mut self,
        seg: &[Cplx],
        lv: &FskLevel,
        c: &Candidate,
        white: &[u8],
        accept_exact: bool,
    ) -> Option<(FrameBytes, bool)> {
        if !self.read_tones(seg, lv, c.start, c.offset) {
            return None;
        }
        for msb in [true, false] {
            if !self.decode_bits(lv, msb) {
                return None;
            }
            let f = self.frame(lv, white)?;
            if crc::frame_ok(f.as_slice()) {
                return Some((f, true));
            }
            if accept_exact && msb && self.reencodes_exactly(lv) {
                return Some((f, false));
            }
        }
        None
    }
}

impl Default for Workspace {
    fn default() -> Self {
        Self::new()
    }
}

/// Keep `out` sorted best first (pilots, then energy), one entry per start
/// within two rows.
fn insert(out: &mut [Candidate], found: &mut usize, c: Candidate) {
    let better =
        |a: &Candidate, b: &Candidate| a.hits > b.hits || (a.hits == b.hits && a.energy > b.energy);
    if let Some(i) = out[..*found]
        .iter()
        .position(|o| o.start.abs_diff(c.start) <= 2)
    {
        if better(&c, &out[i]) {
            // Remove it, then insert below.
            out.copy_within(i + 1..*found, i);
            *found -= 1;
        } else {
            return;
        }
    }
    let mut at = *found;
    while at > 0 && better(&c, &out[at - 1]) {
        at -= 1;
    }
    if at >= out.len() {
        return;
    }
    let end = (*found + 1).min(out.len());
    out.copy_within(at..end - 1, at + 1);
    out[at] = c;
    *found = end;
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn candidates_stay_sorted_and_merge_near_starts() {
        let mut out = [Candidate::default(); 3];
        let mut n = 0;
        let c = |start, hits| Candidate {
            start,
            offset: 0,
            hits,
            energy: 0.0,
        };
        insert(&mut out, &mut n, c(10, 15));
        insert(&mut out, &mut n, c(50, 20));
        insert(&mut out, &mut n, c(11, 18)); // replaces start 10
        insert(&mut out, &mut n, c(90, 14));
        insert(&mut out, &mut n, c(130, 16));
        assert_eq!(n, 3);
        assert_eq!(
            out.iter()
                .map(|c| (c.start, c.hits))
                .collect::<std::vec::Vec<_>>(),
            [(50, 20), (11, 18), (130, 16)]
        );
    }

    #[test]
    fn on_air_bits_match_vara_by_ears_encoder() {
        // vara-by-ear's `turbo_encode` (commit 39a44cf, run 2026-12-16) on
        // levels of table state 0x123486, info bit i = ((7i + 3) mod 5 < 2):
        // FNV-1a of the on-air bits.
        use crate::format::ROWS_500;
        use crate::tables::{generate, Seen};
        let mut seen = Seen::new();
        let mut lv = FskLevel::new();
        for (number, want) in [
            (1usize, 0x041e_5c12_cb4c_aaa9u64),
            (3, 0x6bdb_95f7_4060_9085),
            (15, 0x13cf_e1ca_1d42_8c78),
        ] {
            assert!(generate(&ROWS_500, number, 0x123486, &mut seen, &mut lv));
            let (n, k) = (lv.n as usize, lv.k as usize);
            let info: std::vec::Vec<u8> = (0..k).map(|i| ((i * 7 + 3) % 5 < 2) as u8).collect();
            let mut coded = [0u8; MAX_N];
            assert!(
                turbo::encode(&info, &lv.turbo[..k], lv.period as usize, &mut coded[..n]).is_some()
            );
            let mut h = 0xcbf2_9ce4_8422_2325u64;
            for i in 0..n {
                h ^= coded[lv.channel[i] as usize] as u64;
                h = h.wrapping_mul(0x100_0000_01b3);
            }
            assert_eq!(h, want, "level {number}");
        }
    }

    #[test]
    fn fft_finds_a_tone_at_its_quarter_bin() {
        let fft = Fft::new();
        // Tone at quarter bin 230 of a sps-128 row: (230 - 256) * 750 / 128 Hz.
        let f = (230.0 - 256.0) * 750.0 / 128.0;
        let seg: std::vec::Vec<Cplx> = (0..64)
            .map(|i| {
                let a = 2.0 * core::f32::consts::PI * f * i as f32 / 750.0;
                [
                    (1000.0 * libm::cosf(a)) as i16,
                    (1000.0 * libm::sinf(a)) as i16,
                ]
            })
            .collect();
        let mut p = [0.0; MAX_FFT];
        assert!(fft.power(&seg, 0, 32, 128, &mut p));
        let best = (180..330).max_by(|&a, &b| at_q(&p, 128, a).total_cmp(&at_q(&p, 128, b)));
        assert_eq!(best, Some(230));
        assert!(!fft.power(&seg, 40, 32, 128, &mut p));
    }
}
