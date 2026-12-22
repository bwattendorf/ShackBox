//! MSK144 transmit: build audio samples for a sequence of identical frames.
//!
//! Continuous-phase MSK written as offset-QPSK with half-sine pulses, per
//! the paper: odd frame bits on I, even on Q, each a half-sine pulse of
//! length two bit periods (1 ms), the Q stream delayed by one bit period;
//! `s(t) = I(t) cos(2*pi*fc*t) - Q(t) sin(2*pi*fc*t)` with `fc` = 1500 Hz.
//! The envelope is constant (that is what MSK gives), so `amp` is the peak.
//! Nothing here keys a radio; it only fills a sample buffer.

use crate::{frame_bits, CARRIER_HZ, CODE_BITS, FRAME_BITS, FS_HZ, SPB};
use core::f32::consts::PI;

/// Half-sine pulse value at sample `u` within a pulse of `2*spb` samples.
fn pulse(u: usize, spb: usize) -> f32 {
    libm::sinf(PI * (u as f32) / (2.0 * spb as f32))
}

/// Samples produced for `n_frames` frames at `spb` samples per bit.
pub fn sample_len(n_frames: usize, spb: usize) -> usize {
    n_frames * FRAME_BITS * spb + spb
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
    let l = bits.len();
    let n = l * spb + spb;
    let amp_of = |k: usize| -> f32 {
        if let Some(a) = active {
            if !a.get(k).copied().unwrap_or(false) {
                return 0.0;
            }
        }
        if bits[k] & 1 == 1 {
            1.0
        } else {
            -1.0
        }
    };
    let two = 2 * spb;
    for n_idx in 0..n {
        // I: odd bits (1, 3, 5, ...), pulse m covers [m*2spb, (m+2)*spb).
        let mi = n_idx / two;
        let ki = 2 * mi + 1;
        let i = if ki < l {
            amp_of(ki) * pulse(n_idx - mi * two, spb)
        } else {
            0.0
        };
        // Q: even bits (0, 2, 4, ...), delayed by one bit period.
        let q = if n_idx >= spb {
            let nn = n_idx - spb;
            let mq = nn / two;
            let kq = 2 * mq;
            if kq < l {
                amp_of(kq) * pulse(nn - mq * two, spb)
            } else {
                0.0
            }
        } else {
            0.0
        };
        put(n_idx, i, q);
    }
}

/// Modulate `n_frames` identical frames of `code` into `out` as 16-bit audio
/// at `FS_HZ * spb / SPB`. Returns the number of samples written (0 if `out`
/// is too small; see [`sample_len`]). `amp` is the peak amplitude.
pub fn modulate(
    code: &[u8; CODE_BITS],
    n_frames: usize,
    spb: usize,
    amp: f32,
    out: &mut [i16],
) -> usize {
    modulate_at(code, n_frames, spb, amp, CARRIER_HZ, out)
}

/// As [`modulate`] but at an arbitrary carrier, so tests can place the signal
/// off the nominal 1500 Hz to exercise the receiver's frequency search.
pub(crate) fn modulate_at(
    code: &[u8; CODE_BITS],
    n_frames: usize,
    spb: usize,
    amp: f32,
    carrier_hz: f32,
    out: &mut [i16],
) -> usize {
    let frame = frame_bits(code);
    // The bit stream is n_frames copies of the 144 frame bits.
    let total_bits = n_frames * FRAME_BITS;
    let need = total_bits * spb + spb;
    if out.len() < need || n_frames == 0 || spb == 0 {
        return 0;
    }
    // Sample rate for the carrier phase.
    let fs = (FS_HZ as usize * spb / SPB) as f32;
    let w = 2.0 * PI * carrier_hz / fs;
    // Build a bit view that repeats the frame; baseband() needs a slice, so
    // wrap the repeat with a small index map via a closure over `frame`.
    // We modulate per sample reading bits on the fly.
    let frame_len = FRAME_BITS;
    let spb2 = 2 * spb;
    let bit_at = |k: usize| -> f32 {
        if k >= total_bits {
            return 0.0;
        }
        if frame[k % frame_len] & 1 == 1 {
            1.0
        } else {
            -1.0
        }
    };
    for (n_idx, slot) in out.iter_mut().take(need).enumerate() {
        let mi = n_idx / spb2;
        let ki = 2 * mi + 1;
        let i = if ki < total_bits {
            bit_at(ki) * pulse(n_idx - mi * spb2, spb)
        } else {
            0.0
        };
        let q = if n_idx >= spb {
            let nn = n_idx - spb;
            let mq = nn / spb2;
            let kq = 2 * mq;
            if kq < total_bits {
                bit_at(kq) * pulse(nn - mq * spb2, spb)
            } else {
                0.0
            }
        } else {
            0.0
        };
        let ph = w * n_idx as f32;
        let s = i * libm::cosf(ph) - q * libm::sinf(ph);
        let v = (amp * s).clamp(-32768.0, 32767.0);
        *slot = v as i16;
    }
    need
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::encode;

    #[test]
    fn constant_envelope() {
        let code = encode("CQ K1ABC FN42").expect("packable");
        // Build baseband and check |I+jQ| ~ 1 away from the very edges.
        let frame = frame_bits(&code);
        let mut bits = [0u8; FRAME_BITS * 2];
        for (o, &b) in bits.iter_mut().zip(frame.iter().chain(frame.iter())) {
            *o = b;
        }
        let mut env_min = f32::INFINITY;
        let mut env_max: f32 = 0.0;
        baseband(&bits, SPB, None, |idx, i, q| {
            // skip the first and last bit period where a channel is ramping in
            if idx > SPB && idx < bits.len() * SPB - SPB {
                let e = libm::sqrtf(i * i + q * q);
                env_min = env_min.min(e);
                env_max = env_max.max(e);
            }
        });
        assert!(
            env_min > 0.95 && env_max < 1.05,
            "envelope {env_min}..{env_max}"
        );
    }

    #[test]
    fn modulate_fills_expected_length_and_amplitude() {
        let code = encode("CQ K1ABC FN42").expect("packable");
        let n_frames = 3;
        let need = sample_len(n_frames, SPB);
        let mut buf = vec![0i16; need + 10];
        let n = modulate(&code, n_frames, SPB, 10000.0, &mut buf);
        assert_eq!(n, need);
        let peak = buf
            .iter()
            .take(n)
            .map(|&v| v.unsigned_abs() as i32)
            .max()
            .unwrap_or(0);
        assert!((9000..=10001).contains(&peak), "peak {peak}");
    }

    #[test]
    fn too_small_buffer_writes_nothing() {
        let code = encode("CQ K1ABC FN42").expect("packable");
        let mut buf = [0i16; 10];
        assert_eq!(modulate(&code, 1, SPB, 10000.0, &mut buf), 0);
    }
}
