//! Call / talkgroup / room metadata and mapping it across modes.
//!
//! Numeric modes (DMR, NXDN, dPMR, P25) address by ID; callsign modes
//! (YSF, D-STAR, M17) by text. Reframing between a numeric and a callsign
//! mode cannot invent the other form by itself: turning a DMR radio ID
//! into a callsign (or back) needs a lookup table (IDS.BIN / RadioID) the
//! caller owns. The mapper carries across what is directly equivalent and
//! reports, in `MetaLoss`, exactly what the caller must still fill in.

use crate::Mode;

/// Longest callsign / room field carried (YSF's is 10 characters).
pub const CALL_LEN: usize = 10;

/// How a mode names stations.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Addressing {
    /// Numeric IDs (DMR radio ID / talkgroup, NXDN, dPMR, P25 SU / TG).
    Numeric,
    /// Callsigns / room names (YSF, D-STAR, M17).
    Callsign,
}

/// A callsign or room name, up to `CALL_LEN` printable ASCII bytes.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Call {
    bytes: [u8; CALL_LEN],
    len: u8,
}

impl Call {
    /// Build from ASCII text, trimming trailing spaces and cutting past
    /// `CALL_LEN`. Non-printable bytes are dropped. An empty result is
    /// still a valid (empty) call.
    pub fn new(text: &[u8]) -> Call {
        let mut bytes = [b' '; CALL_LEN];
        let mut len = 0usize;
        for &c in text.iter() {
            if len >= CALL_LEN {
                break;
            }
            // keep printable ASCII only
            if (0x20..=0x7e).contains(&c) {
                if let Some(slot) = bytes.get_mut(len) {
                    *slot = c;
                    len += 1;
                }
            }
        }
        // trim trailing spaces
        while len > 0 && bytes.get(len - 1) == Some(&b' ') {
            len -= 1;
        }
        Call {
            bytes,
            len: len as u8,
        }
    }

    /// The text (trailing spaces already trimmed).
    pub fn text(&self) -> &[u8] {
        let n = self.len as usize;
        self.bytes.get(..n).unwrap_or(&[])
    }

    /// True if empty.
    pub fn is_empty(&self) -> bool {
        self.len == 0
    }
}

/// Call / talkgroup / room for one voice stream. A field a mode does not
/// use is `None`.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Meta {
    /// Numeric source (DMR radio ID, NXDN / dPMR unit, P25 source SU).
    pub src_id: Option<u32>,
    /// Numeric destination (talkgroup / group ID).
    pub dst_id: Option<u32>,
    /// Source callsign (YSF source, D-STAR MYCALL, M17 source).
    pub src_call: Option<Call>,
    /// Destination callsign / room (YSF destination, D-STAR UR).
    pub dst_call: Option<Call>,
    /// A group (talkgroup / room) call rather than a private / individual
    /// one.
    pub group: bool,
}

/// What a mapping could not carry across by itself. Each flag means the
/// caller must fill the field from a lookup (callsign<->ID) before the
/// destination frame goes out.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct MetaLoss {
    /// Destination addresses by callsign but only a numeric source ID was
    /// given: look the source call up.
    pub need_src_call: bool,
    /// As above for the destination call / room.
    pub need_dst_call: bool,
    /// Destination addresses by ID but only a source callsign was given:
    /// look the source ID up.
    pub need_src_id: bool,
    /// As above for the destination ID.
    pub need_dst_id: bool,
    /// The source ID did not fit the destination's field; the low bits
    /// were kept.
    pub src_id_truncated: bool,
    /// The destination ID did not fit; the low bits were kept.
    pub dst_id_truncated: bool,
}

impl MetaLoss {
    /// True if nothing was lost.
    pub fn clean(&self) -> bool {
        !(self.need_src_call
            || self.need_dst_call
            || self.need_src_id
            || self.need_dst_id
            || self.src_id_truncated
            || self.dst_id_truncated)
    }
}

/// Mask a value to `bits` low bits.
fn mask_bits(v: u32, bits: u8) -> u32 {
    if bits >= 32 {
        v
    } else {
        v & ((1u32 << bits) - 1)
    }
}

/// Map a source mode's metadata to the destination mode's, filling what is
/// directly equivalent and reporting the rest in `MetaLoss`. Does not
/// invent IDs or callsigns (no lookup table here).
pub fn map_meta(src: Mode, dst: Mode, m: &Meta) -> (Meta, MetaLoss) {
    let mut out = Meta {
        group: m.group,
        ..Meta::default()
    };
    let mut loss = MetaLoss::default();
    let _ = src; // addressing is a property of the modes, read via dst/src below

    match dst.addressing() {
        Addressing::Numeric => {
            // destination wants IDs
            match m.src_id {
                Some(id) => {
                    let (v, cut) = fit(id, dst.src_id_bits());
                    out.src_id = Some(v);
                    loss.src_id_truncated = cut;
                }
                None => {
                    if m.src_call.is_some() {
                        loss.need_src_id = true;
                    }
                }
            }
            match m.dst_id {
                Some(id) => {
                    let (v, cut) = fit(id, dst.dst_id_bits());
                    out.dst_id = Some(v);
                    loss.dst_id_truncated = cut;
                }
                None => {
                    if m.dst_call.is_some() {
                        loss.need_dst_id = true;
                    }
                }
            }
        }
        Addressing::Callsign => {
            // destination wants callsigns / room names
            match m.src_call {
                Some(c) => out.src_call = Some(c),
                None => {
                    if m.src_id.is_some() {
                        loss.need_src_call = true;
                    }
                }
            }
            match m.dst_call {
                Some(c) => out.dst_call = Some(c),
                None => {
                    if m.dst_id.is_some() {
                        loss.need_dst_call = true;
                    }
                }
            }
        }
    }
    (out, loss)
}

/// Fit an ID into a field of `bits` bits (if the mode has one). Returns the
/// (possibly masked) value and whether anything was cut.
fn fit(id: u32, bits: Option<u8>) -> (u32, bool) {
    match bits {
        Some(b) => {
            let v = mask_bits(id, b);
            (v, v != id)
        }
        None => (id, false),
    }
}
