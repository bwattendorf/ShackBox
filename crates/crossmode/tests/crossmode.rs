//! Tests for cross-mode reframing. All IDs, talkgroups, rooms and calls
//! are made up (K1ABC, W1BAW, made-up talkgroups); nothing is on the air.

use crossmode::{
    frames_from_bytes, relationship, Call, Codec, Error, Meta, Mode, Reframer, Relation,
    VoiceFrame, MODES, RING,
};

// ----- a tiny made-up RNG for the fuzz tests (xorshift32) -----
struct Rng(u32);
impl Rng {
    fn new(seed: u32) -> Rng {
        Rng(seed | 1)
    }
    fn next(&mut self) -> u32 {
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        self.0 = x;
        x
    }
    fn byte(&mut self) -> u8 {
        (self.next() & 0xff) as u8
    }
    fn range(&mut self, n: usize) -> usize {
        if n == 0 {
            0
        } else {
            (self.next() as usize) % n
        }
    }
}

// Build a canonical AMBE+2 frame with a recognisable pattern.
fn ambe(tag: u8) -> VoiceFrame {
    let mut b = [0u8; 9];
    for (i, x) in b.iter_mut().enumerate() {
        *x = tag.wrapping_add(i as u8).wrapping_mul(7).wrapping_add(0x11);
    }
    VoiceFrame::new(Codec::Ambe2PlusHalf, &b).expect("9 bytes")
}

// ---------------------------------------------------------------------
// Vocoder compatibility matrix.
// ---------------------------------------------------------------------

#[test]
fn ambe2plus_half_modes_reframe_with_each_other() {
    let half = [Mode::Dmr, Mode::YsfDn, Mode::Nxdn, Mode::Dpmr];
    for &a in &half {
        for &b in &half {
            assert_eq!(
                relationship(a, b),
                Relation::ReframeOnly,
                "{} <-> {} should reframe",
                a.name(),
                b.name()
            );
            assert_eq!(a.codec(), Codec::Ambe2PlusHalf);
        }
    }
}

#[test]
fn nxdn_p25_needs_transcode() {
    // NXDN is AMBE+2 half-rate; P25 Phase 1 is IMBE: different vocoders.
    assert_eq!(Mode::Nxdn.codec(), Codec::Ambe2PlusHalf);
    assert_eq!(Mode::P25P1.codec(), Codec::Imbe);
    assert_eq!(
        relationship(Mode::Nxdn, Mode::P25P1),
        Relation::NeedsTranscode
    );
    assert_eq!(
        relationship(Mode::P25P1, Mode::Nxdn),
        Relation::NeedsTranscode
    );
}

#[test]
fn ysf_vw_not_imbe_so_needs_transcode_with_p25() {
    // YSF VW is full-rate AMBE, not IMBE, despite both being "full rate".
    assert_eq!(Mode::YsfVw.codec(), Codec::AmbeFullRate);
    assert_ne!(Mode::YsfVw.codec(), Mode::P25P1.codec());
    assert_eq!(
        relationship(Mode::YsfVw, Mode::P25P1),
        Relation::NeedsTranscode
    );
}

#[test]
fn dstar_and_m17_reframe_with_nobody_else() {
    for &other in &MODES {
        let want_dstar = if other == Mode::Dstar {
            Relation::ReframeOnly
        } else {
            Relation::NeedsTranscode
        };
        assert_eq!(
            relationship(Mode::Dstar, other),
            want_dstar,
            "D-STAR vs {}",
            other.name()
        );
        let want_m17 = if other == Mode::M17 {
            Relation::ReframeOnly
        } else {
            Relation::NeedsTranscode
        };
        assert_eq!(
            relationship(Mode::M17, other),
            want_m17,
            "M17 vs {}",
            other.name()
        );
    }
}

#[test]
fn p25_has_no_reframe_partner_here() {
    for &other in &MODES {
        let want = if other == Mode::P25P1 {
            Relation::ReframeOnly
        } else {
            Relation::NeedsTranscode
        };
        assert_eq!(
            relationship(Mode::P25P1, other),
            want,
            "P25 vs {}",
            other.name()
        );
    }
}

#[test]
fn relationship_is_symmetric() {
    for &a in &MODES {
        for &b in &MODES {
            assert_eq!(relationship(a, b), relationship(b, a));
        }
    }
}

// ---------------------------------------------------------------------
// Reframer gating.
// ---------------------------------------------------------------------

#[test]
fn reframer_refuses_transcode_pairs() {
    assert_eq!(
        Reframer::new(Mode::Dmr, Mode::Dstar).err(),
        Some(Error::NeedsTranscode)
    );
    assert_eq!(
        Reframer::new(Mode::Nxdn, Mode::P25P1).err(),
        Some(Error::NeedsTranscode)
    );
    assert_eq!(
        Reframer::new(Mode::M17, Mode::Dmr).err(),
        Some(Error::NeedsTranscode)
    );
}

#[test]
fn reframer_accepts_same_codec_pairs() {
    assert!(Reframer::new(Mode::Dmr, Mode::YsfDn).is_ok());
    assert!(Reframer::new(Mode::Nxdn, Mode::Dpmr).is_ok());
    assert!(Reframer::new(Mode::YsfDn, Mode::Dmr).is_ok());
}

#[test]
fn push_rejects_wrong_codec() {
    let mut r = Reframer::new(Mode::Dmr, Mode::YsfDn).unwrap();
    // an IMBE frame into an AMBE+2 reframer
    let imbe = VoiceFrame::new(Codec::Imbe, &[0u8; 18]).unwrap();
    assert_eq!(r.push(&imbe).err(), Some(Error::CodecMismatch));
    assert_eq!(r.pending(), 0);
}

// ---------------------------------------------------------------------
// Round trip: a voice superframe one way and back, bit-identical.
// ---------------------------------------------------------------------

// Pump every source frame through a reframer, draining destination groups
// as they fill and flushing the tail; collect all output frames in order.
fn pump(src: Mode, dst: Mode, frames: &[VoiceFrame]) -> Vec<VoiceFrame> {
    let mut r = Reframer::new(src, dst).expect("reframe-only pair");
    let mut out = Vec::new();
    let mut buf = [ambe(0); RING];
    for f in frames {
        r.push(f).expect("same codec");
        loop {
            let n = r.take_group(&mut buf).expect("buf big enough");
            if n == 0 {
                break;
            }
            out.extend_from_slice(&buf[..n]);
        }
    }
    let n = r.flush(&mut buf).expect("buf big enough");
    out.extend_from_slice(&buf[..n]);
    out
}

#[test]
fn dmr_to_ysf_and_back_is_bit_identical() {
    // a DMR voice superframe: 18 AMBE+2 frames, each distinct.
    let orig: Vec<VoiceFrame> = (0..Mode::Dmr.frames_per_group() as u8).map(ambe).collect();
    assert_eq!(orig.len(), 18);

    // DMR -> YSF DN (regrouped into 5-frame YSF frames)
    let ysf = pump(Mode::Dmr, Mode::YsfDn, &orig);
    assert_eq!(ysf.len(), orig.len(), "no frame lost or added");
    // the voice bytes are untouched by reframing
    for (a, b) in orig.iter().zip(ysf.iter()) {
        assert_eq!(a.bytes(), b.bytes());
    }

    // YSF DN -> DMR (regrouped back into an 18-frame superframe)
    let back = pump(Mode::YsfDn, Mode::Dmr, &ysf);
    assert_eq!(back.len(), orig.len());
    for (a, b) in orig.iter().zip(back.iter()) {
        assert_eq!(a.bytes(), b.bytes(), "bit-identical after the round trip");
        assert_eq!(a, b);
    }
}

#[test]
fn nxdn_to_dmr_and_back_is_bit_identical() {
    let orig: Vec<VoiceFrame> = (0..40u8).map(ambe).collect();
    let dmr = pump(Mode::Nxdn, Mode::Dmr, &orig);
    let back = pump(Mode::Dmr, Mode::Nxdn, &dmr);
    assert_eq!(back.len(), orig.len());
    for (a, b) in orig.iter().zip(back.iter()) {
        assert_eq!(a, b);
    }
}

// ---------------------------------------------------------------------
// Metadata mapping.
// ---------------------------------------------------------------------

#[test]
fn numeric_to_callsign_needs_a_lookup() {
    // DMR (numeric) -> YSF DN (callsign): the source radio ID has no
    // callsign, so the destination call must be looked up.
    let mut r = Reframer::new(Mode::Dmr, Mode::YsfDn).unwrap();
    let m = Meta {
        src_id: Some(3_112_345),
        dst_id: Some(31_012),
        group: true,
        ..Meta::default()
    };
    r.push_meta(&m);
    let loss = r.loss();
    assert!(
        loss.need_src_call,
        "source call must be looked up from the ID"
    );
    assert!(loss.need_dst_call, "destination room must be looked up");
    assert!(r.meta().group, "group flag carries across");
    assert!(r.meta().src_call.is_none());
}

#[test]
fn callsign_to_numeric_needs_a_lookup() {
    // YSF DN (callsign) -> DMR (numeric): the callsigns have no ID.
    let mut r = Reframer::new(Mode::YsfDn, Mode::Dmr).unwrap();
    let m = Meta {
        src_call: Some(Call::new(b"W1BAW")),
        dst_call: Some(Call::new(b"ALL")),
        group: true,
        ..Meta::default()
    };
    r.push_meta(&m);
    let loss = r.loss();
    assert!(loss.need_src_id);
    assert!(loss.need_dst_id);
    assert!(r.meta().group);
    assert!(r.meta().src_id.is_none());
}

#[test]
fn numeric_to_numeric_maps_ids_and_flags_truncation() {
    // DMR (24-bit TG) -> NXDN (16-bit group): a big talkgroup is cut.
    let mut r = Reframer::new(Mode::Dmr, Mode::Nxdn).unwrap();
    let m = Meta {
        src_id: Some(0x00ABCDEF), // 24-bit radio ID
        dst_id: Some(0x012345),   // > 16 bits
        group: false,
        ..Meta::default()
    };
    r.push_meta(&m);
    assert_eq!(r.meta().src_id, Some(0xABCDEF & 0xFFFF)); // NXDN src is 16-bit
    assert!(r.loss().src_id_truncated);
    assert_eq!(r.meta().dst_id, Some(0x2345));
    assert!(r.loss().dst_id_truncated);
    assert!(!r.meta().group);
}

#[test]
fn numeric_to_numeric_clean_when_it_fits() {
    // NXDN -> dPMR: both carry IDs; small values fit without loss.
    let mut r = Reframer::new(Mode::Nxdn, Mode::Dpmr).unwrap();
    let m = Meta {
        src_id: Some(12345),
        dst_id: Some(9),
        group: true,
        ..Meta::default()
    };
    r.push_meta(&m);
    assert_eq!(r.meta().src_id, Some(12345));
    assert_eq!(r.meta().dst_id, Some(9));
    assert!(r.loss().clean());
}

#[test]
fn call_trims_and_cuts() {
    assert_eq!(Call::new(b"W1BAW   ").text(), b"W1BAW");
    assert_eq!(Call::new(b"ABCDEFGHIJKLMNOP").text(), b"ABCDEFGHIJ"); // cut to 10
    assert!(Call::new(b"   ").is_empty());
    // control bytes dropped
    assert_eq!(Call::new(b"A\x01B").text(), b"AB");
}

// ---------------------------------------------------------------------
// Frame parsing.
// ---------------------------------------------------------------------

#[test]
fn voiceframe_checks_length() {
    assert_eq!(
        VoiceFrame::new(Codec::Ambe2PlusHalf, &[0u8; 8]).err(),
        Some(Error::BadFrameLen)
    );
    assert_eq!(
        VoiceFrame::new(Codec::Ambe2PlusHalf, &[0u8; 10]).err(),
        Some(Error::BadFrameLen)
    );
    assert!(VoiceFrame::new(Codec::Ambe2PlusHalf, &[0u8; 9]).is_ok());
    assert!(VoiceFrame::new(Codec::Imbe, &[0u8; 18]).is_ok());
    assert!(VoiceFrame::new(Codec::Codec2_3200, &[0u8; 8]).is_ok());
}

#[test]
fn frames_from_bytes_chunks_and_keeps_the_remainder() {
    let mut out = [ambe(0); 8];
    // two whole 9-byte frames plus 4 leftover bytes
    let buf = [0xAAu8; 9 * 2 + 4];
    let (n, rest) = frames_from_bytes(Codec::Ambe2PlusHalf, &buf, &mut out);
    assert_eq!(n, 2);
    assert_eq!(rest.len(), 4);
    assert_eq!(out[0].bytes(), &[0xAA; 9]);
}

#[test]
fn frames_from_bytes_respects_output_capacity() {
    let mut out = [ambe(0); 2];
    let buf = [0u8; 9 * 5];
    let (n, rest) = frames_from_bytes(Codec::Ambe2PlusHalf, &buf, &mut out);
    assert_eq!(n, 2);
    assert_eq!(rest.len(), 9 * 3);
}

// ---------------------------------------------------------------------
// FIFO bounds.
// ---------------------------------------------------------------------

#[test]
fn fifo_drops_oldest_when_full_and_counts_it() {
    let mut r = Reframer::new(Mode::Dmr, Mode::YsfDn).unwrap();
    // push RING + 3 frames without draining
    for i in 0..(RING as u8 + 3) {
        r.push(&ambe(i)).unwrap();
    }
    assert_eq!(r.pending(), RING);
    assert_eq!(r.dropped(), 3);
    // the oldest 3 (tags 0,1,2) were dropped; the front is now tag 3
    let mut out = [ambe(0); RING];
    let n = r.flush(&mut out).unwrap();
    assert_eq!(n, RING);
    assert_eq!(out[0].bytes(), ambe(3).bytes());
    assert_eq!(out[RING - 1].bytes(), ambe(RING as u8 + 2).bytes());
}

#[test]
fn take_group_needs_a_full_group() {
    let mut r = Reframer::new(Mode::Dmr, Mode::YsfDn).unwrap(); // group = 5
    let mut out = [ambe(0); 8];
    for i in 0..4u8 {
        r.push(&ambe(i)).unwrap();
    }
    assert_eq!(r.take_group(&mut out).unwrap(), 0); // only 4 waiting
    r.push(&ambe(4)).unwrap();
    assert_eq!(r.take_group(&mut out).unwrap(), 5);
    assert_eq!(r.pending(), 0);
}

#[test]
fn take_group_rejects_small_output() {
    let mut r = Reframer::new(Mode::Dmr, Mode::YsfDn).unwrap(); // group = 5
    let mut tiny = [ambe(0); 4];
    assert_eq!(r.take_group(&mut tiny).err(), Some(Error::OutputTooSmall));
}

// ---------------------------------------------------------------------
// Fuzz: parsers and the reframer never panic and stay bounded.
// ---------------------------------------------------------------------

#[test]
fn fuzz_frames_from_bytes() {
    for seed in 1..400u32 {
        let mut rng = Rng::new(seed);
        let codec = match rng.range(5) {
            0 => Codec::Ambe2PlusHalf,
            1 => Codec::AmbeFullRate,
            2 => Codec::Imbe,
            3 => Codec::DstarAmbe,
            _ => Codec::Codec2_3200,
        };
        let len = rng.range(200);
        let mut buf = vec![0u8; len];
        for b in buf.iter_mut() {
            *b = rng.byte();
        }
        let mut out = [VoiceFrame::new(Codec::Imbe, &[0u8; 18]).unwrap(); 16];
        let (n, rest) = frames_from_bytes(codec, &buf, &mut out);
        // never more frames than fit, never a partial frame
        assert!(n <= out.len());
        assert!(n * codec.frame_len() + rest.len() <= buf.len() || buf.is_empty());
        assert!(rest.len() < codec.frame_len().max(1) || n == out.len());
        for f in out.iter().take(n) {
            assert_eq!(f.bytes().len(), codec.frame_len());
        }
    }
}

#[test]
fn fuzz_reframer_sequence_is_lossless_and_bounded() {
    // Random pushes and drains through an AMBE+2 reframer: every frame
    // that is not dropped comes out once, in order, byte-identical, and
    // the FIFO never exceeds RING.
    for seed in 1..300u32 {
        let mut rng = Rng::new(seed);
        let mut r = Reframer::new(Mode::Dmr, Mode::Nxdn).unwrap();
        let mut pushed: Vec<VoiceFrame> = Vec::new();
        let mut got: Vec<VoiceFrame> = Vec::new();
        let mut buf = [ambe(0); RING];
        let steps = 40 + rng.range(120);
        for _ in 0..steps {
            if rng.range(3) != 0 {
                let f = ambe(rng.byte());
                pushed.push(f);
                r.push(&f).unwrap();
            } else {
                let n = r.take_group(&mut buf).unwrap();
                got.extend_from_slice(&buf[..n]);
            }
            assert!(r.pending() <= RING);
        }
        let n = r.flush(&mut buf).unwrap();
        got.extend_from_slice(&buf[..n]);

        // output = the pushed frames minus the oldest `dropped` of them
        let dropped = r.dropped() as usize;
        assert_eq!(got.len(), pushed.len() - dropped);
        for (a, b) in pushed.iter().skip(dropped).zip(got.iter()) {
            assert_eq!(a, b, "order and bytes preserved");
        }
    }
}

#[test]
fn every_mode_has_a_nonzero_group_and_a_codec() {
    for &m in &MODES {
        assert!(m.frames_per_group() > 0);
        assert!(m.codec().frame_len() > 0);
    }
}
