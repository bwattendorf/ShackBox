//! The signal's shape: continuous-phase MSK written as offset-QPSK with
//! half-sine pulses, per the paper. Odd frame bits on I, even on Q, each a
//! half-sine pulse of length two bit periods (1 ms), bit k's pulse starting k
//! bit periods in. The receiver's sync references are made with it; it can
//! not make a transmission (no parity bits, see the crate's description).

use core::f32::consts::PI;

/// Half-sine pulse value at sample `u` within a pulse of `2*spb` samples.
fn pulse(u: usize, spb: usize) -> f32 {
    libm::sinf(PI * (u as f32) / (2.0 * spb as f32))
}

/// Baseband (I, Q) at sample `n` of a stream of `len` bits, each given by
/// `level` as -1, +1, or 0 for a bit left out.
fn iq(n: usize, len: usize, spb: usize, level: &impl Fn(usize) -> f32) -> (f32, f32) {
    // Two pulses overlap here: bit k's second half and bit k + 1's first.
    let one = |k: usize| {
        if k < len {
            level(k) * pulse(n - k * spb, spb)
        } else {
            0.0
        }
    };
    let k = n / spb;
    let new = one(k);
    let old = if k > 0 { one(k - 1) } else { 0.0 };
    if k % 2 == 1 {
        (new, old)
    } else {
        (old, new)
    }
}

/// Baseband I/Q for a bit stream, written by calling `put(index, i, q)` for
/// every output sample. Bits are 0/1; `active[k]` false leaves bit `k` out
/// (amplitude 0), used to build the sync-only reference in the receiver.
pub(crate) fn baseband<F: FnMut(usize, f32, f32)>(
    bits: &[u8],
    spb: usize,
    active: Option<&[bool]>,
    mut put: F,
) {
    let level = |k: usize| match active {
        Some(a) if !a.get(k).copied().unwrap_or(false) => 0.0,
        _ => sign(bits[k]),
    };
    for n in 0..bits.len() * spb + spb {
        let (i, q) = iq(n, bits.len(), spb, &level);
        put(n, i, q);
    }
}

fn sign(bit: u8) -> f32 {
    if bit & 1 == 1 {
        1.0
    } else {
        -1.0
    }
}
