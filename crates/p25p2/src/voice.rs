//! The voice frame hand-off. Phase 2 carries speech as 72-bit frames of the
//! half-rate AMBE+2 vocoder (the C0..C3 fields, with the same FEC and
//! interleave a DMR voice frame uses). **This crate never decodes them into
//! audio**: the vocoder is patent- and licence-encumbered and out of scope.
//! It only hands the raw frame bits to a sink, tagged with the slot and
//! whether the call is encrypted, so the firmware can route them to a
//! vocoder that the user supplies, or drop them.

/// One 72-bit voice frame, bit 0 the most significant (as read off the air).
#[derive(Clone, Copy)]
pub struct VoiceFrame {
    /// The 72 frame bits, most-significant first.
    pub bits: [u8; 72],
    /// The slot (logical channel) the frame came from, 0 or 1.
    pub slot: u8,
    /// The call is encrypted (ALGID is not clear): the bits are ciphertext,
    /// never decrypted here.
    pub encrypted: bool,
}

impl VoiceFrame {
    /// Pack the 72 bits into 9 bytes, most-significant bit first.
    pub fn to_bytes(&self) -> [u8; 9] {
        let mut out = [0u8; 9];
        for (i, &b) in self.bits.iter().enumerate() {
            if b & 1 != 0 {
                out[i / 8] |= 0x80 >> (i % 8);
            }
        }
        out
    }
}

/// Where decoded voice frames go. The follower calls [`Self::frame`] for each
/// one. A sink that only wants audio can ignore encrypted frames.
pub trait VoiceSink {
    /// A voice frame was recovered.
    fn frame(&mut self, frame: &VoiceFrame);
}

/// A sink that drops everything (useful when no vocoder is attached).
pub struct NullSink;
impl VoiceSink for NullSink {
    fn frame(&mut self, _frame: &VoiceFrame) {}
}

/// A sink that counts frames per slot and keeps the last one, for tests and
/// status.
#[derive(Default, Clone, Copy)]
pub struct CountSink {
    /// Frames seen on each slot.
    pub count: [u32; 2],
    /// Encrypted frames seen.
    pub encrypted: u32,
    /// The most recent frame's bytes (for a test to check).
    pub last: [u8; 9],
}

impl VoiceSink for CountSink {
    fn frame(&mut self, frame: &VoiceFrame) {
        let s = (frame.slot & 1) as usize;
        self.count[s] = self.count[s].saturating_add(1);
        if frame.encrypted {
            self.encrypted = self.encrypted.saturating_add(1);
        }
        self.last = frame.to_bytes();
    }
}
