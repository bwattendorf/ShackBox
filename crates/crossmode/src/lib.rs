//! Cross-mode reframing for ShackBox's built-in hotspot.
//!
//! The hotspot can bridge the radio on one digital-voice mode to a network
//! or reflector on another. When both modes use the *same* vocoder, the
//! voice does not have to be decoded to audio and re-encoded (transcoded):
//! the vocoder frames are already the same bits, so a bridge only has to
//! move each voice frame out of one mode's frame structure and into the
//! other's, and carry the call / talkgroup / room across. That is
//! "reframing", and it is all this crate does. Pairs whose vocoders differ
//! need transcoding (a decode + re-encode on the ARM), which is **not**
//! here: this crate refuses them so a caller cannot silently corrupt audio.
//!
//! This crate works on *canonical* vocoder frames, the de-interleaved
//! channel bits each mode's own receiver/encoder already produces (the
//! firmware vocoder's `ambe_encode_frame` 9-byte AMBE+2 frame, `imbe_*`
//! 18-byte IMBE frame, and so on). Undoing a mode's on-air interleave,
//! sync, FEC on the non-voice fields and scrambling is the job of that
//! mode's decoder (e.g. `crates/dpmr` already hands out "the four raw
//! 72-bit TCH blocks"); reframing then never touches the vocoder bits, so
//! a frame comes out of the destination byte-identical to the source.
//!
//! No float crosses any interface; nothing here transmits, decodes audio
//! or talks to a network. `no_std`, allocation-free, fixed buffers.
//!
//! Which pairs reframe and which need transcoding is in
//! `docs/cloud/hotspot-xmode.md`; the facts come from published protocol
//! documents only (see `docs/PROVENANCE.md`), never from any gateway's
//! source.
#![no_std]
#![forbid(unsafe_code)]

pub mod meta;
pub mod reframe;

pub use meta::{Addressing, Call, Meta, MetaLoss};
pub use reframe::{Reframer, RING};

/// The widest canonical vocoder frame this crate carries, in bytes (IMBE
/// and full-rate AMBE are 18 bytes = 144 channel bits).
pub const MAX_FRAME: usize = 18;

/// A vocoder, named by its channel-frame bit layout. Two voice frames can
/// be reframed between modes **iff** their vocoder is the same variant:
/// equality here is exactly "the channel bits mean the same thing", which
/// is what makes a byte-for-byte move safe.
///
/// Note that D-STAR's AMBE and DMR's AMBE+2 are *different* variants even
/// though both are 9-byte frames: D-STAR is 3600x2400 (2400 voice bits
/// plus 1200 FEC) with its own interleave, AMBE+2 is 3600x2450, so their
/// 49-bit parameter sets are not interchangeable. Likewise YSF VW's
/// full-rate AMBE is not P25's IMBE.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Codec {
    /// DVSI AMBE+2 half-rate (3600x2450), the 9-byte / 72-bit channel
    /// frame MSB-first as a DMR voice burst carries three of them.
    /// DMR, YSF DN (V/D), NXDN and dPMR all use this, identically.
    Ambe2PlusHalf,
    /// Full-rate AMBE (7200), YSF VW ("Voice Wide"). An 18-byte frame.
    /// This is NOT IMBE, so it does not reframe with P25.
    AmbeFullRate,
    /// IMBE full-rate (7200x4400), P25 Phase 1. The 18-byte / 144-bit
    /// channel frame MSB-first after the P25 interleave is undone.
    Imbe,
    /// D-STAR's AMBE (3600x2400), its own interleave and C1 parity. A
    /// 9-byte frame, but not interchangeable with AMBE+2.
    DstarAmbe,
    /// Codec 2 3200 (M17), one 64-bit (8-byte) frame per 20 ms.
    Codec2_3200,
}

impl Codec {
    /// Bytes in one canonical channel frame of this vocoder.
    pub const fn frame_len(self) -> usize {
        match self {
            Codec::Ambe2PlusHalf | Codec::DstarAmbe => 9,
            Codec::AmbeFullRate | Codec::Imbe => 18,
            Codec::Codec2_3200 => 8,
        }
    }
}

/// A digital-voice mode the hotspot can bridge.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mode {
    /// DMR (ETSI TS 102 361-1), AMBE+2 half-rate.
    Dmr,
    /// Yaesu System Fusion V/D ("DN", Digital Narrow), AMBE+2 half-rate.
    YsfDn,
    /// Yaesu System Fusion Voice Wide ("VW"), full-rate AMBE.
    YsfVw,
    /// NXDN (NXDN Technical Specifications), AMBE+2 half-rate.
    Nxdn,
    /// dPMR (ETSI TS 102 490 / TS 102 658), AMBE+2 half-rate.
    Dpmr,
    /// P25 Phase 1 (TIA-102), IMBE.
    P25P1,
    /// D-STAR, its own AMBE.
    Dstar,
    /// M17, Codec 2 3200.
    M17,
}

/// Every mode, for tables, tests and the docs.
pub const MODES: [Mode; 8] = [
    Mode::Dmr,
    Mode::YsfDn,
    Mode::YsfVw,
    Mode::Nxdn,
    Mode::Dpmr,
    Mode::P25P1,
    Mode::Dstar,
    Mode::M17,
];

impl Mode {
    /// The vocoder this mode carries voice in.
    pub const fn codec(self) -> Codec {
        match self {
            Mode::Dmr | Mode::YsfDn | Mode::Nxdn | Mode::Dpmr => Codec::Ambe2PlusHalf,
            Mode::YsfVw => Codec::AmbeFullRate,
            Mode::P25P1 => Codec::Imbe,
            Mode::Dstar => Codec::DstarAmbe,
            Mode::M17 => Codec::Codec2_3200,
        }
    }

    /// How many voice frames a caller should group into one on-air
    /// superframe / network frame of this mode, so a reframer can emit
    /// destination-sized groups. These are documented best-known counts
    /// (see `docs/cloud/hotspot-xmode.md`); some are flagged uncertain
    /// there. Correctness of the vocoder bits does not depend on them.
    pub const fn frames_per_group(self) -> usize {
        match self {
            // 6 bursts (A-F), 3 AMBE frames each (ETSI TS 102 361-1).
            Mode::Dmr => 18,
            // V/D mode 1: 5 VCH per 100 ms frame (Yaesu digital standards).
            Mode::YsfDn | Mode::YsfVw => 5,
            // 4 voice frames per NXDN superframe.
            Mode::Nxdn => 4,
            // 4 TCH blocks per dPMR payload frame (crates/dpmr).
            Mode::Dpmr => 4,
            // 9 IMBE frames per P25 Logical Data Unit (TIA-102).
            Mode::P25P1 => 9,
            // D-STAR superframe: 21 frames, counter 0..20 (frame 0 sync).
            Mode::Dstar => 21,
            // Two Codec 2 3200 frames per 40 ms M17 stream frame.
            Mode::M17 => 2,
        }
    }

    /// How this mode addresses source and destination: by numeric ID
    /// (DMR radio ID / talkgroup, NXDN unit / group, P25 SU / TG) or by
    /// callsign (YSF, D-STAR, M17). Decides what the metadata mapper can
    /// carry across and what needs a callsign<->ID lookup the caller must
    /// supply (IDS.BIN / RadioID).
    pub const fn addressing(self) -> Addressing {
        match self {
            Mode::Dmr | Mode::Nxdn | Mode::Dpmr | Mode::P25P1 => Addressing::Numeric,
            Mode::YsfDn | Mode::YsfVw | Mode::Dstar | Mode::M17 => Addressing::Callsign,
        }
    }

    /// Bits in this mode's numeric source ID, or `None` if it addresses by
    /// callsign. Used to flag when a source ID from another mode will not
    /// fit (it is kept, low bits, and the loss is reported).
    pub const fn src_id_bits(self) -> Option<u8> {
        match self {
            Mode::Dmr => Some(24),
            Mode::Nxdn => Some(16),
            Mode::Dpmr => Some(24),
            Mode::P25P1 => Some(24),
            _ => None,
        }
    }

    /// Bits in this mode's numeric destination ID (talkgroup / group), or
    /// `None` for callsign addressing.
    pub const fn dst_id_bits(self) -> Option<u8> {
        match self {
            Mode::Dmr => Some(24),
            Mode::Nxdn => Some(16),
            Mode::Dpmr => Some(24),
            Mode::P25P1 => Some(16),
            _ => None,
        }
    }

    /// A short stable name, for the docs and logs.
    pub const fn name(self) -> &'static str {
        match self {
            Mode::Dmr => "DMR",
            Mode::YsfDn => "YSF DN",
            Mode::YsfVw => "YSF VW",
            Mode::Nxdn => "NXDN",
            Mode::Dpmr => "dPMR",
            Mode::P25P1 => "P25 Phase 1",
            Mode::Dstar => "D-STAR",
            Mode::M17 => "M17",
        }
    }
}

/// Whether two modes can be bridged by reframing alone.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Relation {
    /// Same vocoder: the voice frames move across byte-for-byte.
    ReframeOnly,
    /// Different vocoders: a bridge would have to decode to audio and
    /// re-encode. Out of scope for this crate.
    NeedsTranscode,
}

/// How a source mode relates to a destination mode for the hotspot.
pub const fn relationship(a: Mode, b: Mode) -> Relation {
    // `Codec` derives Eq but match-on-equality keeps this `const`.
    if codec_eq(a.codec(), b.codec()) {
        Relation::ReframeOnly
    } else {
        Relation::NeedsTranscode
    }
}

const fn codec_eq(a: Codec, b: Codec) -> bool {
    matches!(
        (a, b),
        (Codec::Ambe2PlusHalf, Codec::Ambe2PlusHalf)
            | (Codec::AmbeFullRate, Codec::AmbeFullRate)
            | (Codec::Imbe, Codec::Imbe)
            | (Codec::DstarAmbe, Codec::DstarAmbe)
            | (Codec::Codec2_3200, Codec::Codec2_3200)
    )
}

/// Why a cross-mode call failed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// The two modes do not share a vocoder; a bridge would need
    /// transcoding, which this crate does not do.
    NeedsTranscode,
    /// A voice frame's vocoder is not the one this reframer carries.
    CodecMismatch,
    /// A voice frame's byte length is not right for its vocoder.
    BadFrameLen,
    /// The output slice a caller passed is too small for a group.
    OutputTooSmall,
}

/// One canonical vocoder voice frame: the de-interleaved channel bits,
/// MSB-first, exactly as the mode's own decoder/encoder presents them.
/// Reframing copies these bytes verbatim; it never looks inside.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct VoiceFrame {
    codec: Codec,
    len: u8,
    data: [u8; MAX_FRAME],
}

impl VoiceFrame {
    /// A zero-length placeholder, only for seeding a fixed array that is
    /// filled before use (its bytes are never read as a real frame).
    pub const fn placeholder() -> VoiceFrame {
        VoiceFrame {
            codec: Codec::Ambe2PlusHalf,
            len: 0,
            data: [0u8; MAX_FRAME],
        }
    }

    /// Make a frame from a vocoder and its channel bytes. The byte count
    /// must be exactly the vocoder's frame length, or `BadFrameLen`.
    pub fn new(codec: Codec, bytes: &[u8]) -> Result<Self, Error> {
        if bytes.len() != codec.frame_len() {
            return Err(Error::BadFrameLen);
        }
        let mut data = [0u8; MAX_FRAME];
        // bytes.len() == frame_len() <= MAX_FRAME, so this cannot overrun.
        for (d, s) in data.iter_mut().zip(bytes.iter()) {
            *d = *s;
        }
        Ok(VoiceFrame {
            codec,
            len: codec.frame_len() as u8,
            data,
        })
    }

    /// This frame's vocoder.
    pub const fn codec(&self) -> Codec {
        self.codec
    }

    /// The channel bytes (`codec().frame_len()` of them).
    pub fn bytes(&self) -> &[u8] {
        let n = self.len as usize;
        self.data.get(..n).unwrap_or(&[])
    }
}

/// Split a buffer of concatenated channel bytes into whole voice frames of
/// one vocoder, as a mode's receiver hands over a superframe. Stops at the
/// first short remainder (returned as `rest`), so a truncated buffer never
/// makes a partial frame. `out` receives up to `out.len()` frames; the
/// return is `(frames_written, leftover_bytes)`.
pub fn frames_from_bytes<'a>(
    codec: Codec,
    buf: &'a [u8],
    out: &mut [VoiceFrame],
) -> (usize, &'a [u8]) {
    let fl = codec.frame_len();
    if fl == 0 {
        return (0, buf);
    }
    let mut n: usize = 0;
    let mut off: usize = 0;
    while n < out.len() {
        let end = match off.checked_add(fl) {
            Some(e) if e <= buf.len() => e,
            _ => break,
        };
        match buf.get(off..end) {
            Some(chunk) => match VoiceFrame::new(codec, chunk) {
                Ok(f) => {
                    if let Some(slot) = out.get_mut(n) {
                        *slot = f;
                        n += 1;
                        off = end;
                    } else {
                        break;
                    }
                }
                Err(_) => break,
            },
            None => break,
        }
    }
    (n, buf.get(off..).unwrap_or(&[]))
}
