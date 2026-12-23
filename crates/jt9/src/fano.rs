//! Fano sequential decoder for JT9's K = 32, rate 1/2 code: soft channel
//! bits in, 72 message bits out.
//!
//! The same method as `crates/wspr/src/decode.rs` (this project's own code,
//! written from Fano 1963 and Wozencraft and Jacobs), sized for JT9: 72
//! message bits and 31 tail bits. It walks the code tree one input bit at a
//! time, trying the likelier branch first, and backs up when the path's
//! score falls under a threshold that it tightens as it succeeds and
//! loosens when stuck. The step limit bounds the time.

use crate::{parity, CHANNEL_BITS, CODED_BITS, INPUT_BITS, MESSAGE_BITS, PERM, POLY};

/// How far the threshold moves each time (bits of metric).
const DELTA: f32 = 1.0;

/// Score of a coded bit being `b` given soft value `l` (positive: 1):
/// `log2(2 sigmoid(+-l)) - 1/2`.
fn bit_metric(l: f32, b: u8) -> f32 {
    let x = if b == 1 { l } else { -l };
    let t = if x >= 0.0 {
        libm::log2f(1.0 + libm::expf(-x))
    } else {
        -x * core::f32::consts::LOG2_E + libm::log2f(1.0 + libm::expf(x))
    };
    0.5 - t
}

/// What the decoder found.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Decoded {
    pub bits: [u8; MESSAGE_BITS],
    /// Path score over the input bits; higher is surer.
    pub score: f32,
    pub steps: u32,
}

/// Decode 207 soft channel bits (positive means 1; the last is the pad).
/// `None` if the search took more than `max_steps`.
pub fn decode(soft: &[f32; CHANNEL_BITS], max_steps: u32) -> Option<Decoded> {
    let mut m = [[0.0f32; 2]; CODED_BITS];
    for (k, mk) in m.iter_mut().enumerate() {
        let l = soft[PERM[k] as usize];
        *mk = [bit_metric(l, 0), bit_metric(l, 1)];
    }

    let mut reg = [0u32; INPUT_BITS + 1];
    let mut score = [0.0f32; INPUT_BITS + 1];
    let mut bit = [[0u8; 2]; INPUT_BITS];
    let mut bm = [[0.0f32; 2]; INPUT_BITS];
    let mut nb = [0u8; INPUT_BITS];
    let mut pick = [0u8; INPUT_BITS];

    let prepare = |d: usize,
                   reg: &[u32],
                   bit: &mut [[u8; 2]; INPUT_BITS],
                   bm: &mut [[f32; 2]; INPUT_BITS],
                   nb: &mut [u8; INPUT_BITS]| {
        let branch = |b: u32| -> f32 {
            let r = (reg[d] << 1) | b;
            m[2 * d][parity(r & POLY[0]) as usize] + m[2 * d + 1][parity(r & POLY[1]) as usize]
        };
        if d >= MESSAGE_BITS {
            bit[d] = [0, 0];
            bm[d] = [branch(0), f32::NEG_INFINITY];
            nb[d] = 1;
        } else {
            let (a, b) = (branch(0), branch(1));
            if a >= b {
                bit[d] = [0, 1];
                bm[d] = [a, b];
            } else {
                bit[d] = [1, 0];
                bm[d] = [b, a];
            }
            nb[d] = 2;
        }
    };

    let mut d = 0usize;
    let mut t = 0.0f32;
    prepare(0, &reg, &mut bit, &mut bm, &mut nb);
    let mut steps = 0u32;
    loop {
        steps += 1;
        if steps > max_steps {
            return None;
        }
        let next = score[d] + bm[d][pick[d] as usize];
        if next >= t {
            if score[d] < t + DELTA {
                while next >= t + DELTA {
                    t += DELTA;
                }
            }
            reg[d + 1] = (reg[d] << 1) | bit[d][pick[d] as usize] as u32;
            score[d + 1] = next;
            d += 1;
            if d == INPUT_BITS {
                break;
            }
            pick[d] = 0;
            prepare(d, &reg, &mut bit, &mut bm, &mut nb);
        } else {
            loop {
                if d == 0 || score[d - 1] < t {
                    t -= DELTA;
                    pick[d] = 0;
                    break;
                }
                d -= 1;
                if pick[d] + 1 < nb[d] {
                    pick[d] += 1;
                    break;
                }
            }
        }
    }
    let mut bits = [0u8; MESSAGE_BITS];
    for (i, b) in bits.iter_mut().enumerate() {
        *b = bit[i][pick[i] as usize];
    }
    Some(Decoded {
        bits,
        score: score[INPUT_BITS] / INPUT_BITS as f32,
        steps,
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{channel_bits, conv_encode, message, message_bits};

    struct Lcg(u64);
    impl Lcg {
        fn gauss(&mut self) -> f32 {
            let mut u = || {
                self.0 = self
                    .0
                    .wrapping_mul(6364136223846793005)
                    .wrapping_add(1442695040888963407);
                ((self.0 >> 32) as f64 + 0.5) / 4294967296.0
            };
            let (a, b) = (u(), u());
            ((-2.0 * a.ln()).sqrt() * (2.0 * std::f64::consts::PI * b).cos()) as f32
        }
    }

    fn soft_for(text: &str, sigma: f32, g: &mut Lcg) -> ([f32; CHANNEL_BITS], [u8; MESSAGE_BITS]) {
        let bits = message_bits(message::pack(text).unwrap());
        let ch = channel_bits(&conv_encode(&bits));
        let mut s = [0.0f32; CHANNEL_BITS];
        for (o, &b) in s.iter_mut().zip(&ch) {
            // BPSK-like soft value with LLR scaling 2/sigma^2.
            let y = if b == 1 { 1.0 } else { -1.0 } + sigma * g.gauss();
            *o = 2.0 * y / (sigma * sigma);
        }
        (s, bits)
    }

    #[test]
    fn clean_and_noisy_soft_bits_decode() {
        let mut g = Lcg(5);
        for sigma in [0.3, 0.6, 0.8] {
            for text in ["CQ K1ABC FN42", "W9XYZ K1ABC -15", "TNX 73 GL"] {
                let (s, bits) = soft_for(text, sigma, &mut g);
                let d = decode(&s, 200_000).expect("decodes");
                assert_eq!(d.bits, bits, "{text} at {sigma}");
            }
        }
    }

    #[test]
    fn pure_noise_does_not_decode_or_scores_low() {
        let mut g = Lcg(9);
        for _ in 0..20 {
            let mut s = [0.0f32; CHANNEL_BITS];
            for v in s.iter_mut() {
                *v = 2.5 * g.gauss();
            }
            if let Some(d) = decode(&s, 20_000) {
                assert!(d.score < 0.2, "{}", d.score);
            }
        }
    }
}
