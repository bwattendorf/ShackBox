//! ShackBox's own (240, 74) low-density parity-check code for the FST4W
//! frame: 74 information bits (the 50-bit payload plus the 24-bit CRC) to
//! 240 coded bits, and a soft-decision decoder back.
//!
//! WSJT-X FST4W uses a (240, 74) LDPC too, but its parity-check matrix is a
//! fixed array of data in that project's GPL source (`generator_fst4w.dat`),
//! not a rule that can be rebuilt from the published description, so it is
//! not used or reproduced here. This code is ShackBox's own: an
//! irregular-repeat-accumulate (IRA) construction whose information part is
//! drawn by a documented, seeded xorshift generator and whose parity part is
//! a dual-diagonal accumulator. That makes the encoder systematic and the
//! codeword satisfy `H c = 0` by construction, and it decodes with a
//! normalised min-sum belief-propagation decoder. Because the matrix differs
//! from WSJT-X's, the whole frame is NOT bit-compatible with WSJT-X FST4W;
//! the pair here only has to agree with itself (see `docs/cloud/fst4w.md`).
//!
//! `no_std`, no allocation, no panics in the library path.

/// Information bits (50 payload + 24 CRC).
pub const K: usize = 74;
/// Parity bits.
pub const M: usize = 166;
/// Coded bits.
pub const N: usize = K + M;

/// Information columns each parity-check row draws from the payload.
const ROW_W: usize = 3;
/// Most variables in a check: `ROW_W` information bits and up to two
/// accumulator bits.
const MAX_CDEG: usize = ROW_W + 2;
/// Most checks a variable sits in (generous; the real maximum is smaller).
const MAX_VDEG: usize = 24;
/// The seed of the generator that lays out the information part. A fixed
/// constant so the code is the same every build and on every radio.
const SEED: u32 = 0x5BC2_7110;
/// Min-sum normalisation (0..1): damps the check-to-variable messages so
/// the decoder does not over-trust them.
const ALPHA: f32 = 0.8;
/// Belief-propagation sweeps before giving up.
pub const MAX_ITERS: u32 = 60;

fn xorshift(state: &mut u32) -> u32 {
    let mut x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    x
}

/// The code's connections, built once (cheap: a few hundred generator
/// draws). Holds no message state, so it is shared by encode and decode.
pub struct Code {
    /// Variables in each check (information columns then accumulator
    /// columns), and how many.
    cvar: [[u16; MAX_CDEG]; M],
    cdeg: [u8; M],
    /// For each variable, the checks it sits in and the edge index within
    /// that check.
    v_ck: [[u16; MAX_VDEG]; N],
    v_edge: [[u8; MAX_VDEG]; N],
    vdeg: [u8; N],
}

impl Code {
    /// A zeroed code, for a `const` initialiser; build it with
    /// [`Code::new`] (or call [`Code::build`]) before use.
    pub const fn zeroed() -> Self {
        Code {
            cvar: [[0; MAX_CDEG]; M],
            cdeg: [0; M],
            v_ck: [[0; MAX_VDEG]; N],
            v_edge: [[0; MAX_VDEG]; N],
            vdeg: [0; N],
        }
    }

    /// Build the code. Deterministic from [`SEED`].
    pub fn new() -> Self {
        let mut c = Code {
            cvar: [[0; MAX_CDEG]; M],
            cdeg: [0; M],
            v_ck: [[0; MAX_VDEG]; N],
            v_edge: [[0; MAX_VDEG]; N],
            vdeg: [0; N],
        };
        let mut st = SEED;
        for i in 0..M {
            let mut cols = [0u16; MAX_CDEG];
            let mut n = 0usize;
            // ROW_W distinct information columns.
            let mut tries = 0u32;
            while n < ROW_W && tries < 10_000 {
                tries += 1;
                let col = (xorshift(&mut st) % K as u32) as u16;
                if !cols[..n].contains(&col) {
                    cols[n] = col;
                    n += 1;
                }
            }
            // Accumulator columns: parity bit i on the diagonal, and parity
            // bit i-1 on the sub-diagonal.
            cols[n] = (K + i) as u16;
            n += 1;
            if i >= 1 {
                cols[n] = (K + i - 1) as u16;
                n += 1;
            }
            c.cvar[i] = cols;
            c.cdeg[i] = n as u8;
        }
        // The variable-to-check map, from the check lists.
        for i in 0..M {
            for e in 0..c.cdeg[i] as usize {
                let v = c.cvar[i][e] as usize;
                let d = c.vdeg[v] as usize;
                if d < MAX_VDEG {
                    c.v_ck[v][d] = i as u16;
                    c.v_edge[v][d] = e as u8;
                    c.vdeg[v] = (d + 1) as u8;
                }
            }
        }
        c
    }

    /// Encode 74 information bits to the 240 coded bits. Systematic: the
    /// first 74 coded bits are the information, the rest the accumulator
    /// parity. `info[j]` is 0 or 1.
    pub fn encode(&self, info: &[u8; K]) -> [u8; N] {
        let mut code = [0u8; N];
        code[..K].copy_from_slice(info);
        // s[i] = sum of the information bits this check draws.
        let mut prev = 0u8;
        for i in 0..M {
            let mut s = 0u8;
            for e in 0..self.cdeg[i] as usize {
                let v = self.cvar[i][e] as usize;
                if v < K {
                    s ^= info[v] & 1;
                }
            }
            // Accumulate: p[i] = p[i-1] ^ s[i] (p[-1] = 0).
            let p = prev ^ s;
            code[K + i] = p;
            prev = p;
        }
        code
    }

    /// Check that a hard codeword satisfies every parity check.
    pub fn is_codeword(&self, code: &[u8; N]) -> bool {
        for i in 0..M {
            let mut s = 0u8;
            for e in 0..self.cdeg[i] as usize {
                s ^= code[self.cvar[i][e] as usize] & 1;
            }
            if s != 0 {
                return false;
            }
        }
        true
    }

    /// Decode from soft values. `llr[v]` is the log-likelihood ratio of
    /// coded bit `v`, positive meaning 0 is likelier (the usual BP sign).
    /// Returns the 74 information bits and whether every parity check was
    /// satisfied (the caller still checks the CRC). Runs at most
    /// [`MAX_ITERS`] sweeps of normalised min-sum.
    pub fn decode(&self, llr: &[f32; N]) -> ([u8; K], bool) {
        // Edge messages, indexed by check and edge position within it.
        let mut mcv = [[0.0f32; MAX_CDEG]; M]; // check -> variable
        let mut mvc = [[0.0f32; MAX_CDEG]; M]; // variable -> check
                                               // Initialise variable->check with the channel LLR.
        for i in 0..M {
            for e in 0..self.cdeg[i] as usize {
                mvc[i][e] = llr[self.cvar[i][e] as usize];
            }
        }
        let mut hard = [0u8; N];
        for _ in 0..MAX_ITERS {
            // Check update: normalised min-sum over the other edges.
            for i in 0..M {
                let deg = self.cdeg[i] as usize;
                // Sign product and the two smallest magnitudes.
                let mut sign = 1.0f32;
                let mut min1 = f32::INFINITY;
                let mut min2 = f32::INFINITY;
                let mut argmin = 0usize;
                let vc = mvc[i];
                for (e, &x) in vc.iter().enumerate().take(deg) {
                    if x < 0.0 {
                        sign = -sign;
                    }
                    let a = libm::fabsf(x);
                    if a < min1 {
                        min2 = min1;
                        min1 = a;
                        argmin = e;
                    } else if a < min2 {
                        min2 = a;
                    }
                }
                for (e, o) in mcv[i].iter_mut().enumerate().take(deg) {
                    let x = vc[e];
                    let s = if x < 0.0 { -sign } else { sign };
                    let mag = if e == argmin { min2 } else { min1 };
                    *o = ALPHA * s * mag;
                }
            }
            // Variable update: total LLR, then subtract each edge.
            for v in 0..N {
                let deg = self.vdeg[v] as usize;
                let mut total = llr[v];
                for k in 0..deg {
                    let i = self.v_ck[v][k] as usize;
                    let e = self.v_edge[v][k] as usize;
                    total += mcv[i][e];
                }
                hard[v] = if total < 0.0 { 1 } else { 0 };
                for k in 0..deg {
                    let i = self.v_ck[v][k] as usize;
                    let e = self.v_edge[v][k] as usize;
                    mvc[i][e] = total - mcv[i][e];
                }
            }
            if self.is_codeword(&hard) {
                let mut info = [0u8; K];
                info.copy_from_slice(&hard[..K]);
                return (info, true);
            }
        }
        let mut info = [0u8; K];
        info.copy_from_slice(&hard[..K]);
        (info, false)
    }
}

impl Default for Code {
    fn default() -> Self {
        Self::new()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn rand_info(st: &mut u32) -> [u8; K] {
        let mut b = [0u8; K];
        for x in b.iter_mut() {
            *x = (xorshift(st) & 1) as u8;
        }
        b
    }

    // LLR of a bit known to be `b` with confidence `c`: positive means 0.
    fn llr_of(code: &[u8; N], c: f32) -> [f32; N] {
        let mut l = [0.0f32; N];
        for (o, &b) in l.iter_mut().zip(code) {
            *o = if b == 0 { c } else { -c };
        }
        l
    }

    #[test]
    fn the_encoder_makes_valid_codewords() {
        let code = Code::new();
        let mut st = 1;
        for _ in 0..200 {
            let info = rand_info(&mut st);
            let c = code.encode(&info);
            assert!(code.is_codeword(&c));
            assert_eq!(&c[..K], &info);
        }
    }

    #[test]
    fn every_information_bit_is_used() {
        // A column used by no check would be unprotected.
        let code = Code::new();
        for v in 0..K {
            assert!(code.vdeg[v] >= 1, "info bit {v} sits in no check");
        }
        // Parity bits: all but the last sit in two checks.
        for v in K..N - 1 {
            assert!(code.vdeg[v] >= 1);
        }
    }

    #[test]
    fn clean_soft_input_decodes() {
        let code = Code::new();
        let mut st = 7;
        for _ in 0..200 {
            let info = rand_info(&mut st);
            let c = code.encode(&info);
            let (got, ok) = code.decode(&llr_of(&c, 6.0));
            assert!(ok);
            assert_eq!(got, info);
        }
    }

    #[test]
    fn corrects_a_handful_of_hard_errors() {
        // Flip a few coded bits (strong but wrong LLRs) and confirm the
        // decoder pulls them back.
        let code = Code::new();
        let mut st = 99;
        let mut recovered = 0;
        let trials = 100;
        for _ in 0..trials {
            let info = rand_info(&mut st);
            let c = code.encode(&info);
            let mut l = llr_of(&c, 4.0);
            // Flip 6 random bits to the wrong strong value.
            for _ in 0..6 {
                let v = (xorshift(&mut st) % N as u32) as usize;
                l[v] = -l[v];
            }
            let (got, _ok) = code.decode(&l);
            if got == info {
                recovered += 1;
            }
        }
        // The code is strong (rate 0.31): it should fix 6 hard errors almost
        // always.
        assert!(recovered >= 95, "recovered {recovered}/{trials}");
    }
}
