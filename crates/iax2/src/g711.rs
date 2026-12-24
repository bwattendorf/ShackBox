//! G.711 mu-law companding (ITU-T G.711), the audio AllStar carries: 8 kHz,
//! one 8-bit mu-law byte per sample. An IAX2 voice frame of the `ULAW`
//! format is a run of these bytes; a 20 ms frame at 8 kHz is 160 of them.
//!
//! mu-law maps a 16-bit signed linear sample to 8 bits and back. The
//! encoder shifts the sample to 14 bits, clamps it, adds the standard bias,
//! finds the segment (exponent) and mantissa, and complements the result
//! with the sign; the decoder reverses it. The bias, clip and segment-end
//! table are the standard G.711 values, typed here and checked against the
//! well-known reference points in the tests. Integer only.

/// The G.711 mu-law bias (added on the 13-bit scale inside the decoder).
const BIAS: i32 = 0x84;
/// The clamp applied to the 14-bit magnitude (the top of the mu-law range).
const CLIP: i32 = 8159;
/// The upper bound of each segment, on the biased 14-bit scale.
const SEG_END: [i32; 8] = [0x3F, 0x7F, 0xFF, 0x1FF, 0x3FF, 0x7FF, 0xFFF, 0x1FFF];

/// The segment number (0..=7) for a biased magnitude, or 8 if above range.
fn segment(magnitude: i32) -> i32 {
    for (i, end) in SEG_END.iter().enumerate() {
        if magnitude <= *end {
            return i as i32;
        }
    }
    8
}

/// Encode one 16-bit signed linear PCM sample to a mu-law byte.
pub fn encode_sample(pcm16: i16) -> u8 {
    // Reduce to the 14-bit magnitude G.711 works on, split off the sign.
    let mut value = (pcm16 >> 2) as i32;
    let mask: u8 = if value < 0 {
        value = -value;
        0x7F
    } else {
        0xFF
    };
    if value > CLIP {
        value = CLIP;
    }
    value += BIAS >> 2; // 33
    let seg = segment(value);
    if seg >= 8 {
        0x7F ^ mask
    } else {
        let mantissa = ((value >> (seg + 1)) & 0x0F) as u8;
        let uval = ((seg as u8) << 4) | mantissa;
        uval ^ mask
    }
}

/// Decode one mu-law byte to a 16-bit signed linear PCM sample.
pub fn decode_sample(ulaw: u8) -> i16 {
    let u = !ulaw;
    let mut t = (((u & 0x0F) as i32) << 3) + BIAS;
    t <<= (u as i32 & 0x70) >> 4;
    if u & 0x80 != 0 {
        (BIAS - t) as i16
    } else {
        (t - BIAS) as i16
    }
}

/// Encode a block of samples, one byte per sample into `out`. Returns the
/// number of samples encoded (the smaller of the two lengths).
pub fn encode(pcm: &[i16], out: &mut [u8]) -> usize {
    let n = pcm.len().min(out.len());
    for (o, s) in out[..n].iter_mut().zip(pcm[..n].iter()) {
        *o = encode_sample(*s);
    }
    n
}

/// Decode a block of mu-law bytes, one sample per byte into `out`. Returns
/// the number of bytes decoded.
pub fn decode(ulaw: &[u8], out: &mut [i16]) -> usize {
    let n = ulaw.len().min(out.len());
    for (o, b) in out[..n].iter_mut().zip(ulaw[..n].iter()) {
        *o = decode_sample(*b);
    }
    n
}
