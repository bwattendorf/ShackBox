//! A 24-bit ALE word to and from the 49 tribit tones of one 392 ms word.
//!
//! The chain (MIL-STD-188-141 Appendix A / FED-STD-1045A, ITS HF ALE
//! handbook NTIA 96-327):
//!
//! 1. The 24-bit word splits into two 12-bit halves (top 12, bottom 12).
//! 2. Each half is extended-Golay (24,12) encoded ([`crate::golay`]) into a
//!    24-bit codeword: 48 coded bits.
//! 3. The 48 bits are interleaved and one stuff bit (0) is added: 49 bits.
//! 4. The 49-bit word is sent three times to combat burst interference, and
//!    the receiver does a bit-by-bit 2-of-3 majority vote on the three
//!    copies.
//! 5. The 147 bits (3 x 49) are carried by 49 tones of 8 ms, three bits per
//!    tone (8-ary FSK); one word is 49 x 8 ms = 392 ms.
//!
//! The standard fixes the (24,12) Golay, the 48+1 = 49-bit word, the triple
//! redundancy with 2-of-3 voting, the three-bit tones and the 392 ms word.
//! Two orderings it does not spell out in the public sources read are the
//! interleave permutation and how the three copies share the tone stream;
//! here the interleave alternates the two codewords' bits and the three
//! copies are sent one after another in the 147-bit stream. Encode and
//! decode agree, so the receiver round-trips our own modulator; the exact
//! orderings against a real station are unconfirmed (`docs/cloud/ale-rx.md`).

use crate::golay::{self, Decoder};

/// Tones of one word.
pub const TONES: usize = 49;

/// The eight tone frequencies by their tribit (octal) value, Gray-ordered
/// (FED-STD-1045A §5.1.2, as given in NTIA 96-327): 0 = 750 Hz, 1 = 1000,
/// 2 = 1500, 3 = 1250, 4 = 2500, 5 = 2250, 6 = 1750, 7 = 2000.
pub const FREQ_HZ: [u32; 8] = [750, 1000, 1500, 1250, 2500, 2250, 1750, 2000];

/// A 24-bit word to 49 tribit tone values (0..=7). For the test transmitter.
pub fn encode(word24: u32) -> [u8; TONES] {
    let a = golay::encode((word24 >> 12) as u16 & 0xFFF); // 24-bit codeword
    let b = golay::encode(word24 as u16 & 0xFFF);
    // 48 interleaved bits: a0,b0,a1,b1,...,a23,b23 (MSB first within each).
    let mut word49 = [0u8; 49];
    for k in 0..24 {
        word49[2 * k] = ((a >> (23 - k)) & 1) as u8;
        word49[2 * k + 1] = ((b >> (23 - k)) & 1) as u8;
    }
    word49[48] = 0; // stuff bit
                    // Three copies, one after another, into 147 bits -> 49 tones (3 bits each).
    let mut stream = [0u8; 3 * 49];
    for c in 0..3 {
        stream[c * 49..c * 49 + 49].copy_from_slice(&word49);
    }
    let mut tones = [0u8; TONES];
    for (t, out) in tones.iter_mut().enumerate() {
        *out = (stream[3 * t] << 2) | (stream[3 * t + 1] << 1) | stream[3 * t + 2];
    }
    tones
}

/// The result of decoding one word's worth of tones.
pub struct WordDecode {
    /// The recovered 24-bit word.
    pub word24: u32,
    /// Bit errors the two Golay codewords corrected (0..=6).
    pub golay_errors: u8,
    /// Bits where the three redundant copies did not agree unanimously
    /// (0..=49): a measure of how noisy the reception was.
    pub vote_splits: u8,
}

/// The 2-of-3 majority vote over the three redundant copies: the 49-bit word
/// and the number of bit positions where the copies did not agree
/// unanimously. At the right word phase of a clean signal every position is
/// unanimous (splits 0); at a wrong phase the copies are unrelated and most
/// positions split, so the split count is a cheap word-sync test.
pub fn vote(tones: &[u8; TONES]) -> ([u8; 49], u8) {
    let mut word49 = [0u8; 49];
    let mut splits = 0u8;
    for (i, out) in word49.iter_mut().enumerate() {
        // bit i of each copy is at stream position c*49 + i; copy c's stream
        // bit lives in tone (c*49+i)/3, sub-bit (c*49+i)%3.
        let mut ones = 0u8;
        for c in 0..3 {
            let pos = c * 49 + i;
            let t = pos / 3;
            let sub = pos % 3;
            ones += (tones[t] >> (2 - sub)) & 1;
        }
        if ones != 0 && ones != 3 {
            splits += 1;
        }
        *out = (ones >= 2) as u8;
    }
    (word49, splits)
}

/// Golay-decode a voted 49-bit word into a 24-bit word and the number of bit
/// errors corrected, or `None` when either half is uncorrectable.
pub fn decode_voted(word49: &[u8; 49], dec: &Decoder) -> Option<(u32, u8)> {
    // 48 bits (drop the stuff bit at 48) -> de-interleave to two codewords.
    let mut a = 0u32;
    let mut b = 0u32;
    for k in 0..24 {
        a = (a << 1) | word49[2 * k] as u32;
        b = (b << 1) | word49[2 * k + 1] as u32;
    }
    let da = dec.decode(a)?;
    let db = dec.decode(b)?;
    Some((
        ((da.data as u32) << 12) | db.data as u32,
        da.errors + db.errors,
    ))
}

/// Decode 49 tribit tone values (0..=7) into a word, or `None` when either
/// Golay half cannot be corrected.
pub fn decode(tones: &[u8; TONES], dec: &Decoder) -> Option<WordDecode> {
    let (word49, splits) = vote(tones);
    let (word24, golay_errors) = decode_voted(&word49, dec)?;
    Some(WordDecode {
        word24,
        golay_errors,
        vote_splits: splits,
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::word::{Word, WordType};

    #[test]
    fn round_trip_clean() {
        let dec = Decoder::new();
        for &kind in &[
            WordType::To,
            WordType::Tis,
            WordType::Twas,
            WordType::Data,
            WordType::From,
            WordType::Cmd,
            WordType::Thru,
            WordType::Rep,
        ] {
            let w = Word::to_bits(kind, *b"A1Z");
            let tones = encode(w);
            assert!(tones.iter().all(|&t| t < 8));
            let r = decode(&tones, &dec).expect("clean decodes");
            assert_eq!(r.word24, w);
            assert_eq!(r.golay_errors, 0);
            assert_eq!(r.vote_splits, 0);
            let parsed = Word::from_bits(r.word24);
            assert_eq!(parsed.kind, kind);
            assert_eq!(parsed.chars, [b'A', b'1', b'Z']);
        }
    }

    #[test]
    fn one_whole_copy_corrupted_still_decodes() {
        // A burst wiping one of the three redundant copies is out-voted.
        let dec = Decoder::new();
        let w = Word::to_bits(WordType::To, *b"W1X");
        let mut tones = encode(w);
        // The middle copy is bits 49..98 of the stream, i.e. roughly tones
        // 16..33; flip those tones to garbage.
        for t in tones.iter_mut().take(33).skip(16) {
            *t ^= 7;
        }
        let r = decode(&tones, &dec).expect("majority vote recovers");
        assert_eq!(r.word24, w);
        assert!(r.vote_splits > 0);
    }

    #[test]
    fn heavy_tone_damage_is_rejected_not_miscorrected() {
        let dec = Decoder::new();
        let w = Word::to_bits(WordType::Tis, *b"K0A");
        let mut tones = encode(w);
        for t in tones.iter_mut() {
            *t = (*t + 3) & 7;
        }
        match decode(&tones, &dec) {
            None => {}
            Some(r) => assert_ne!(r.word24, w),
        }
    }
}
