//! WSPR decoder back end: soft symbols in, a packed message out.
//!
//! The channel code is the K = 32, rate 1/2 convolutional code of
//! [`crate::fec_bits`]. It is decoded with a Fano sequential decoder: it
//! walks the code tree one input bit at a time, always trying the likelier
//! branch first, and backs up when the path's score falls under a threshold
//! that it tightens as it succeeds and loosens when it is stuck. Written
//! from the algorithm's description (Fano 1963; Wozencraft and Jacobs), not
//! from any existing decoder.
//!
//! There is no CRC in a WSPR message, so a decode of noise can look valid.
//! [`decode`] checks that the numbers unpack to a real type 1 message, and
//! the caller should insist on a consistent repeat before trusting a spot.
//!
//! No allocation; the step limit bounds the time.

use crate::{unpack, Message, Packed, SYMBOLS, SYNC};

const INPUT_BITS: usize = 81; // 50 message bits and 31 tail zeros
const MESSAGE_BITS: usize = 50;
const POLY: [u32; 2] = [0xF2D0_5351, 0xE461_3C47];

/// How far the threshold moves each time (in bits of metric).
const DELTA: f32 = 1.0;
/// Mean size of a soft value after scaling. Too small makes every path look
/// alike; too large makes a single noisy bit look fatal.
const LLR_SCALE: f32 = 2.5;

/// The tone energies of each symbol (the four WSPR tones, lowest first) to
/// one soft value per coded bit, in channel (interleaved) order: positive
/// means the bit is probably 1. The sync bit of each symbol is known, so
/// only the two tones that carry it are compared.
pub fn soft_from_energies(e: &[[f32; 4]; SYMBOLS]) -> [f32; SYMBOLS] {
    let mut d = [0.0f32; SYMBOLS];
    let mut sum = 0.0;
    for ((o, e), &s) in d.iter_mut().zip(e).zip(&SYNC) {
        let s = s as usize;
        *o = libm::sqrtf(e[s + 2].max(0.0)) - libm::sqrtf(e[s].max(0.0));
        sum += libm::fabsf(*o);
    }
    let mean = sum / SYMBOLS as f32;
    if mean > 0.0 {
        for o in d.iter_mut() {
            *o *= LLR_SCALE / mean;
        }
    }
    d
}

/// Position of each coded bit in the channel order: `coded[k]` was sent as
/// channel bit `perm[k]`.
fn perm() -> [u8; SYMBOLS] {
    let mut p = [0u8; SYMBOLS];
    let mut k = 0;
    for i in 0..256u32 {
        let j = (i as u8).reverse_bits() as usize;
        if j < SYMBOLS {
            p[k] = j as u8;
            k += 1;
        }
    }
    p
}

/// Score of a coded bit being `b`, given the soft value `l` (positive for 1):
/// log2 of how much likelier the received value makes it than a coin toss,
/// less the code rate (0.5): `log2(2 * sigmoid(x)) - 0.5` for x = +-l.
fn bit_metric(l: f32, b: u8) -> f32 {
    let x = if b == 1 { l } else { -l };
    // log2(sigmoid(x)) = -log2(1 + e^-x), computed without overflow.
    let t = if x >= 0.0 {
        libm::log2f(1.0 + libm::expf(-x))
    } else {
        -x * core::f32::consts::LOG2_E + libm::log2f(1.0 + libm::expf(x))
    };
    0.5 - t
}

#[inline]
fn parity(x: u32) -> u8 {
    (x.count_ones() & 1) as u8
}

/// What the decoder found.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Decoded {
    pub packed: Packed,
    pub message: Message,
    /// Path score divided by the number of bits; higher is surer. Noise
    /// that happens to decode scores well under a real signal.
    pub score: f32,
    /// Steps the search took.
    pub steps: u32,
}

/// What the decoder found, whatever the 50 bits mean.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct RawDecoded {
    pub packed: Packed,
    /// As [`Decoded::score`].
    pub score: f32,
    /// Steps the search took.
    pub steps: u32,
}

/// Decode 162 soft values (see [`soft_from_energies`]). `max_steps` bounds
/// the search (tens of thousands is a few milliseconds; a real signal at
/// the edge of copy can need a few hundred thousand). `None` if the search
/// gave up or the result is not a valid message.
pub fn decode(soft: &[f32; SYMBOLS], max_steps: u32) -> Option<Decoded> {
    let r = decode_raw(soft, max_steps)?;
    Some(Decoded {
        packed: r.packed,
        message: unpack(r.packed)?,
        score: r.score,
        steps: r.steps,
    })
}

/// As [`decode`], but the 50 bits come back whatever they mean, for formats
/// that carry other contents on WSPR's channel (MarsChat). Nothing checks
/// them here: the caller must.
pub fn decode_raw(soft: &[f32; SYMBOLS], max_steps: u32) -> Option<RawDecoded> {
    // Metrics per coded bit, in code order.
    let p = perm();
    let mut m = [[0.0f32; 2]; SYMBOLS];
    for k in 0..SYMBOLS {
        let l = soft[p[k] as usize];
        m[k] = [bit_metric(l, 0), bit_metric(l, 1)];
    }

    // The path: register and score at each depth, and at each depth which
    // branches there are, best first.
    let mut reg = [0u32; INPUT_BITS + 1];
    let mut score = [0.0f32; INPUT_BITS + 1];
    let mut bit = [[0u8; 2]; INPUT_BITS]; // input bit of the best, second best
    let mut bm = [[0.0f32; 2]; INPUT_BITS]; // their branch metrics
    let mut nb = [0u8; INPUT_BITS]; // branches at this depth
    let mut pick = [0u8; INPUT_BITS]; // which one the path is on

    // Fill in the branch table for depth d from reg[d].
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
            // The tail is all zeros: one branch.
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
            // Forward. Tighten the threshold only on the first visit.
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
            // Backward: find an untried branch at a node whose own score
            // still clears the threshold, or loosen the threshold.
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

    // The 50 message bits are the register's history.
    let mut bits = [0u8; INPUT_BITS];
    for (i, b) in bits.iter_mut().enumerate() {
        *b = bit[i][pick[i] as usize];
    }
    let mut call = 0u32;
    for &b in &bits[..28] {
        call = (call << 1) | b as u32;
    }
    let mut gp = 0u32;
    for &b in &bits[28..MESSAGE_BITS] {
        gp = (gp << 1) | b as u32;
    }
    Some(RawDecoded {
        packed: Packed {
            call,
            grid_power: gp,
        },
        score: score[INPUT_BITS] / INPUT_BITS as f32,
        steps,
    })
}
