//! AX.25 version 2.2 XID (Exchange Identification) parameter negotiation.
//!
//! The XID frame's information field carries a parameter-negotiation group,
//! built from the published AX.25 v2.2 specification (see
//! `docs/PROVENANCE.md`): a format identifier, a group identifier, a group
//! length and then a run of (parameter-identifier, length, value) triples.
//! This module encodes the parameters ShackBox offers and parses what a peer
//! offers; the link ([`crate::Link`]) does the negotiation and the fallback.
//!
//! The layout here was rebuilt from the specification's rules, not copied.
//! It has only been exercised between our own links; it has never been tried
//! against another vendor's station, so the exact on-wire bytes for a real
//! TNC are unverified.

/// XID control field (a U frame): `1 0 1 P/F 1 1 1 1`, so `0xAF` with P/F 0.
pub const XID_CONTROL: u8 = 0xAF;

const FI: u8 = 0x82; // general-purpose XID information
const GI: u8 = 0x80; // parameter negotiation group

// Parameter identifiers (PI) we use.
const PI_CLASSES: u8 = 2;
const PI_HDLC_OPT: u8 = 3;
const PI_IFIELD_RX: u8 = 6; // I field length receive, in bits
const PI_WINDOW_RX: u8 = 8; // window size receive (k)
const PI_ACK_TIMER: u8 = 9; // acknowledge timer T1, in ms
const PI_RETRIES: u8 = 10; // retries N2

// HDLC Optional Functions bits (PI 3, three octets). Bit N sits in octet
// `N >> 3` (first octet first) at position `N & 7` counting from the least
// significant bit. From the specification: REJ is bit 1, SREJ is bit 2,
// modulo 8 is bit 10, modulo 128 is bit 11; bits 7, 13, 15 and 17 are always
// set. The example value 0x86 0xA8 0x02 is SREJ+REJ with modulo 128.
const OPT1_BASE: u8 = 0x80; // bit 7
const OPT1_REJ: u8 = 0x02; // bit 1
const OPT1_SREJ: u8 = 0x04; // bit 2
const OPT2_BASE: u8 = 0xA0; // bits 13 and 15
const OPT2_MOD8: u8 = 0x04; // bit 10
const OPT2_MOD128: u8 = 0x08; // bit 11
const OPT3: u8 = 0x02; // bit 17

/// Largest XID information field we build or accept.
pub const XID_MAX: usize = 40;

/// The negotiable parameters a station offers (or the result after
/// negotiation). Absent parameters in a received frame keep these defaults.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct XidParams {
    /// The station can use selective reject.
    pub srej: bool,
    /// The station can use implicit reject (true for us always).
    pub rej: bool,
    /// Modulo-128 sequence numbers.
    pub modulo128: bool,
    /// Window size the station will accept on receive (k).
    pub rx_window: u8,
    /// I field length the station will accept on receive, in bytes.
    pub rx_paclen: u16,
    /// Acknowledge timer T1, milliseconds.
    pub t1_ms: u32,
    /// Retry count N2.
    pub n2: u8,
}

impl XidParams {
    /// The version 2.2 defaults (used for a parameter a peer leaves out).
    pub const DEFAULT: XidParams = XidParams {
        srej: false,
        rej: true,
        modulo128: false,
        rx_window: 4,
        rx_paclen: 256,
        t1_ms: 3000,
        n2: 10,
    };

    /// Build the XID information field into `out`; its length, or `None` if
    /// it does not fit.
    pub fn encode(&self, out: &mut [u8]) -> Option<usize> {
        // Parameter field first, so we know its length for GL.
        let mut p = [0u8; XID_MAX];
        let mut n = 0usize;
        let mut put = |n: &mut usize, bytes: &[u8]| -> Option<()> {
            let end = *n + bytes.len();
            if end > p.len() {
                return None;
            }
            p[*n..end].copy_from_slice(bytes);
            *n = end;
            Some(())
        };
        // Classes of Procedures: half duplex, balanced.
        put(&mut n, &[PI_CLASSES, 2, 0x21, 0x00])?;
        // HDLC Optional Functions.
        let opt1 =
            OPT1_BASE | if self.rej { OPT1_REJ } else { 0 } | if self.srej { OPT1_SREJ } else { 0 };
        let opt2 = OPT2_BASE
            | if self.modulo128 {
                OPT2_MOD128
            } else {
                OPT2_MOD8
            };
        put(&mut n, &[PI_HDLC_OPT, 3, opt1, opt2, OPT3])?;
        // I field length receive, in bits.
        let bits = (self.rx_paclen as u32).saturating_mul(8);
        put(&mut n, &[PI_IFIELD_RX, 2, (bits >> 8) as u8, bits as u8])?;
        // Window size receive.
        put(&mut n, &[PI_WINDOW_RX, 1, self.rx_window])?;
        // Acknowledge timer T1 (capped to two octets).
        let t1 = self.t1_ms.min(0xFFFF) as u16;
        put(&mut n, &[PI_ACK_TIMER, 2, (t1 >> 8) as u8, t1 as u8])?;
        // Retries N2.
        put(&mut n, &[PI_RETRIES, 1, self.n2])?;

        let total = 4 + n; // FI, GI, GL(2), params
        if total > out.len() {
            return None;
        }
        out[0] = FI;
        out[1] = GI;
        out[2] = (n >> 8) as u8;
        out[3] = n as u8;
        out[4..total].copy_from_slice(&p[..n]);
        Some(total)
    }

    /// Parse an XID information field. Returns the parameters it carries,
    /// with [`XidParams::DEFAULT`] filling in anything it leaves out, or
    /// `None` if it is not a parameter-negotiation XID we understand.
    pub fn decode(info: &[u8]) -> Option<XidParams> {
        if info.len() < 4 || info[0] != FI || info[1] != GI {
            return None;
        }
        let gl = ((info[2] as usize) << 8) | info[3] as usize;
        let body = info.get(4..4 + gl)?;
        let mut out = XidParams::DEFAULT;
        let mut i = 0usize;
        while i + 2 <= body.len() {
            let pi = body[i];
            let pl = body[i + 1] as usize;
            let pv = body.get(i + 2..i + 2 + pl)?;
            match pi {
                PI_HDLC_OPT if pl >= 2 => {
                    out.rej = pv[0] & OPT1_REJ != 0;
                    out.srej = pv[0] & OPT1_SREJ != 0;
                    out.modulo128 = pv[1] & OPT2_MOD128 != 0;
                }
                PI_IFIELD_RX if pl >= 1 => {
                    // Up to four octets of bit count, high order first.
                    let mut bits: u32 = 0;
                    for &b in pv.iter().take(4) {
                        bits = (bits << 8) | b as u32;
                    }
                    out.rx_paclen = (bits / 8).min(u16::MAX as u32) as u16;
                }
                PI_WINDOW_RX if pl >= 1 => out.rx_window = pv[0],
                PI_ACK_TIMER if pl >= 1 => {
                    let mut ms: u32 = 0;
                    for &b in pv.iter().take(4) {
                        ms = (ms << 8) | b as u32;
                    }
                    out.t1_ms = ms;
                }
                PI_RETRIES if pl >= 1 => out.n2 = pv[0],
                _ => {} // Classes of Procedures and anything else: ignored.
            }
            i += 2 + pl;
        }
        Some(out)
    }
}

/// Negotiate the parameters to use from our offer and the peer's offer.
///
/// Following the specification's rules: the HDLC optional functions
/// (SREJ/REJ, modulo) revert to the lesser capability both offer; the window
/// and I-field length are notifications, so each side keeps within the
/// other's stated receive limit (we take the smaller); the acknowledge timer
/// and the retry count take the greater (safer) value.
pub fn negotiate(ours: &XidParams, peer: &XidParams) -> Negotiated {
    Negotiated {
        srej: ours.srej && peer.srej,
        // Our transmit window must stay within the peer's receive window.
        tx_window: ours.rx_window.min(peer.rx_window),
        // Our transmit I field must stay within the peer's receive length.
        tx_paclen: ours.rx_paclen.min(peer.rx_paclen),
        t1_ms: ours.t1_ms.max(peer.t1_ms),
        n2: ours.n2.max(peer.n2),
    }
}

/// The agreed working parameters from [`negotiate`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Negotiated {
    pub srej: bool,
    pub tx_window: u8,
    pub tx_paclen: u16,
    pub t1_ms: u32,
    pub n2: u8,
}
