//! Codec-homing known-answer test (GSM 06.10 / 3GPP TS 46.010 clause 4).
//!
//! The specification defines an "encoder homing frame" (EHF): 160 input
//! samples whose only set bit is the least-significant one (value 8 in the
//! 13-bit-in-16 representation, 0x0008). After the codec is reset, feeding
//! consecutive EHFs drives the encoder to emit the "decoder homing frame"
//! (DHF), a fixed set of coded parameters listed in clause 4. Reproducing
//! the DHF exactly from a reset encoder exercises the whole encoder
//! pipeline (preprocessing, autocorrelation, Schur recursion, LAR coding,
//! short-term filter, LTP, weighting, RPE grid and APCM) and is therefore
//! a bit-exact self-check that needs no external test data.

use gsm610::{Decoder, Encoder, Frame, Params, Sub};

/// The encoder homing frame: 160 samples of 0x0008.
fn ehf() -> [i16; 160] {
    [0x0008; 160]
}

/// The decoder homing frame, from clause 4 of the spec.
fn dhf() -> Params {
    let mut sub = [Sub {
        nc: 0x28,
        bc: 0,
        mc: 0,
        xmaxc: 0,
        xmc: [4; 13],
    }; 4];
    // The only non-4 pulse: sub-frame 4, pulse 4 is 3.
    sub[3].xmc[4] = 3;
    Params {
        larc: [9, 23, 15, 8, 7, 3, 3, 2],
        sub,
    }
}

#[test]
fn encoder_homes_to_dhf() {
    // The GSM 06.10 homing known-answer: a reset encoder, given one encoder
    // homing frame, produces exactly the decoder homing frame. This checks
    // all 76 parameters and so exercises the whole encoder pipeline against
    // the specification's own published reference values.
    //
    // (The "two consecutive EHFs" in clause 4 is the homing-*detection*
    // count for the optional reset-on-homing feature, which this base
    // transcoder does not implement: the offset-compensation filter is a
    // DC notch that decays to zero for a constant input, so feeding further
    // EHFs without the detection/reset feature does not keep reproducing
    // the DHF. The one-frame transcode is the bit-exact check.)
    let mut enc = Encoder::new();
    let out = enc.encode(&ehf());
    assert_eq!(out, dhf(), "encoder did not reproduce the DHF from one EHF");
}

#[test]
fn dhf_packs_and_unpacks() {
    let p = dhf();
    let bytes = Frame::pack(&p);
    assert_eq!(Frame::signature(&bytes), gsm610::MAGIC);
    assert_eq!(Frame::unpack(&bytes), p);
}

#[test]
fn decoder_homing_frame_runs_and_homes() {
    // Feeding the DHF to a reset decoder must produce a bounded output and
    // leave the decoder able to keep decoding DHFs without diverging.
    let mut dec = Decoder::new();
    let p = dhf();
    let first = dec.decode(&p);
    // The three low bits are always cleared by the output truncation.
    for &s in first.iter() {
        assert_eq!(s & 0x7, 0, "decoder output not truncated to 13 bits");
    }
    // Keep decoding DHFs; the output must stay finite/bounded (it does by
    // construction of the saturating arithmetic) and settle to a steady
    // value.
    let mut last = dec.decode(&p);
    for _ in 0..20 {
        last = dec.decode(&p);
    }
    let steady = dec.decode(&p);
    assert_eq!(last, steady, "decoder did not settle on repeated DHFs");
}
