//! Encode/decode round-trip and robustness tests.
//!
//! GSM 06.10 is lossy, so the decoded signal is not equal to the input;
//! these tests check that the whole chain reconstructs a recognisable
//! signal, is deterministic, never panics on any input (including
//! full-scale noise, which drives the autocorrelation scaling and APCM
//! normalisation paths), and keeps every coded parameter in range.

use gsm610::{Decoder, Encoder, Frame, Sub};

/// A simple deterministic 16-bit LCG for test signals (so tests need no
/// external data).
struct Lcg(u32);
impl Lcg {
    fn next_i16(&mut self) -> i16 {
        self.0 = self.0.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
        (self.0 >> 16) as i16
    }
}

/// Make a 13-bit-valid sample (low 3 bits clear), as GSM input is.
fn q13(x: i32) -> i16 {
    let c = x.clamp(-32768, 32767);
    (c & !0x7) as i16
}

#[test]
fn sine_round_trip_keeps_energy_and_shape() {
    let mut enc = Encoder::new();
    let mut dec = Decoder::new();
    // 10 frames of a ~500 Hz sine at 8 kHz, amplitude ~8000.
    let mut in_energy = 0i64;
    let mut out_energy = 0i64;
    let mut cross = 0i64;
    // Integer sine via a small lookup to avoid floats across the crate;
    // here in the test (std) a float table is fine.
    let table: [i16; 16] = {
        let mut t = [0i16; 16];
        let mut i = 0;
        while i < 16 {
            let v = (8000.0 * (core::f64::consts::TAU * i as f64 / 16.0).sin()) as i32;
            t[i] = q13(v);
            i += 1;
        }
        t
    };
    let mut phase = 0usize;
    // Warm up two frames (filter state), then measure.
    for frame_idx in 0..12 {
        let mut input = [0i16; 160];
        for s in input.iter_mut() {
            *s = table[phase % 16];
            phase += 1;
        }
        let p = enc.encode(&input);
        // every parameter in range
        for &l in p.larc.iter() {
            assert!((0..=63).contains(&l));
        }
        for sb in p.sub.iter() {
            assert!((40..=120).contains(&sb.nc));
            assert!((0..=3).contains(&sb.bc));
            assert!((0..=3).contains(&sb.mc));
            assert!((0..=63).contains(&sb.xmaxc));
            for &x in sb.xmc.iter() {
                assert!((0..=7).contains(&x));
            }
        }
        let out = dec.decode(&p);
        if frame_idx >= 4 {
            for k in 0..160 {
                in_energy += (input[k] as i64) * (input[k] as i64);
                out_energy += (out[k] as i64) * (out[k] as i64);
                cross += (input[k] as i64) * (out[k] as i64);
            }
        }
    }
    assert!(in_energy > 0 && out_energy > 0);
    // Output energy within a factor of ~2 of input (lossy but level-keeping).
    assert!(
        out_energy * 2 > in_energy && in_energy * 2 > out_energy,
        "energy drift: in={in_energy} out={out_energy}"
    );
    // Strong positive correlation: normalised cross-correlation > 0.7.
    // cross^2 / (in*out) > 0.49.
    let lhs = (cross as i128) * (cross as i128);
    let rhs = (in_energy as i128) * (out_energy as i128);
    assert!(lhs * 100 > rhs * 49, "weak correlation: cross={cross}");
}

#[test]
fn deterministic() {
    let mut a = Encoder::new();
    let mut b = Encoder::new();
    let mut rng = Lcg(12345);
    for _ in 0..8 {
        let mut input = [0i16; 160];
        for s in input.iter_mut() {
            *s = q13(rng.next_i16() as i32);
        }
        assert_eq!(a.encode(&input), b.encode(&input));
    }
}

#[test]
fn full_scale_noise_never_panics_and_round_trips() {
    // Full-scale noise drives the autocorrelation down-scaling (scalauto)
    // and APCM normalisation. We only require that nothing panics, every
    // parameter is in range, and the decoded output stays within the
    // 16-bit range — not bit-exactness (that needs the official sequences).
    let mut enc = Encoder::new();
    let mut dec = Decoder::new();
    let mut rng = Lcg(0xdead_beef);
    for _ in 0..16 {
        let mut input = [0i16; 160];
        for s in input.iter_mut() {
            // full 13-bit range
            *s = q13(rng.next_i16() as i32);
        }
        let p = enc.encode(&input);
        for &l in p.larc.iter() {
            assert!((0..=63).contains(&l));
        }
        for sb in p.sub.iter() {
            assert!((40..=120).contains(&sb.nc));
            assert!((0..=3).contains(&sb.bc));
            assert!((0..=3).contains(&sb.mc));
            assert!((0..=63).contains(&sb.xmaxc));
            for &x in sb.xmc.iter() {
                assert!((0..=7).contains(&x));
            }
        }
        let out = dec.decode(&p);
        for &s in out.iter() {
            // truncation clears the low 3 bits
            assert_eq!(s & 0x7, 0);
        }
    }
}

#[test]
fn encode_decode_through_packed_frames_matches_direct() {
    // Packing the parameters and unpacking them must not change the decode.
    let mut enc = Encoder::new();
    let mut dec_direct = Decoder::new();
    let mut dec_packed = Decoder::new();
    let mut rng = Lcg(777);
    for _ in 0..8 {
        let mut input = [0i16; 160];
        for s in input.iter_mut() {
            *s = q13(rng.next_i16() as i32);
        }
        let p = enc.encode(&input);
        let bytes = Frame::pack(&p);
        let p2 = Frame::unpack(&bytes);
        assert_eq!(p, p2);
        assert_eq!(dec_direct.decode(&p), dec_packed.decode(&p2));
    }
}

#[test]
fn unpack_never_panics_on_arbitrary_bytes() {
    // Any 33 bytes must decode without panicking (untrusted input).
    let mut dec = Decoder::new();
    let mut rng = Lcg(0x5151_5151);
    for _ in 0..64 {
        let mut bytes = [0u8; 33];
        for b in bytes.iter_mut() {
            *b = (rng.next_i16() as u16 & 0xff) as u8;
        }
        let p = Frame::unpack(&bytes);
        // nc may be out of the nominal 40..=120 here; the decoder must
        // still not panic.
        let _ = dec.decode(&p);
    }
}

#[test]
fn neutral_filter_decodes_quietly() {
    // A flat spectrum (each LARc code maps to LAR 0, i.e. the stored value
    // -MIC) with near-zero excitation must decode to a quiet signal. (The
    // all-zero-byte frame is instead a degenerate extreme filter, exercised
    // by `unpack_never_panics_on_arbitrary_bytes`.)
    let mut dec = Decoder::new();
    let p = gsm610::Params {
        larc: [32, 32, 16, 16, 8, 8, 4, 4],
        sub: [Sub::default(); 4],
    };
    for _ in 0..4 {
        let out = dec.decode(&p);
        for &s in out.iter() {
            assert!(
                s.abs() < 4096,
                "unexpectedly loud output for a flat, quiet frame"
            );
        }
    }
}
